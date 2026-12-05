#define _GNU_SOURCE
#include "ingest.h"
#include "db.h"
#include "collections.h"
#include "fetch.h"
#include "extract.h"
#include "url.h"
#include "ms_compat.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#ifdef HAVE_ZLIB
#include <zlib.h>
#endif

static void fnv_hex(const char *s, char out[17]) {
    unsigned long long h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) { h ^= *p; h *= 1099511628211ULL; }
    snprintf(out, 17, "%016llx", h);
}

static void host_of(const char *url, char *out, size_t cap) {
    out[0] = 0;
    CURLU *u = curl_url();
    if (u && curl_url_set(u, CURLUPART_URL, url, 0) == CURLUE_OK) {
        char *h = NULL;
        if (curl_url_get(u, CURLUPART_HOST, &h, 0) == CURLUE_OK && h) {
            snprintf(out, cap, "%s", h);
            for (char *x = out; *x; x++) *x = (char)tolower((unsigned char)*x);
            curl_free(h);
        }
        curl_url_cleanup(u);
    }
}

static int store_page(const char *mem_path, const char *url, const char *title,
                      const char *ctype, const char *text, const char *via) {
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) return -1;
    sqlite3 *h = db_handle(db);
    char host[256]; host_of(url, host, sizeof host);
    char hash[17]; fnv_hex(text, hash);
    corpus_page_t pg;
    memset(&pg, 0, sizeof pg);
    pg.canonical_url = url;
    pg.final_url = url;
    pg.title = title;
    pg.status_code = 200;
    pg.content_type = ctype;
    pg.bytes = (long long)strlen(text);
    pg.content_hash = hash;
    pg.host = host;
    pg.path_key = "/";
    const char *ps[] = { text };
    pg.passages = ps;
    pg.passage_count = 1;
    int64_t pid = 0;
    int ac = db_acquire_page(db, &pg, &pid);
    if (ac == 0) {
        char coll[256];
        if (collection_current(h, coll, sizeof coll) == 0) collection_label(h, pid, coll);
        registry_upsert(db, url, host, title, text, NULL, NULL, via, 0);
    }
    db_close(db);
    return ac == 0 ? 0 : (ac == 1 ? 0 : -1);
}

static int fetch_text(const char *url, char *body, size_t cap, long timeout_ms) {
    fetch_result_t fr;
    char err[128] = {0};
    if (fetch_url(url, &fr, timeout_ms, cap, NULL, err, sizeof err) != 0) return -1;
    size_t n = fr.body_len < cap - 1 ? fr.body_len : cap - 1;
    if (fr.body) memcpy(body, fr.body, n);
    body[n] = 0;
    fetch_result_free(&fr);
    return 0;
}

static void jstr(const char *js, const char *key, char *out, size_t cap) {
    out[0] = 0;
    char pat[64]; snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(js, pat);
    if (!p) return;
    p = strchr(p + strlen(pat), ':');
    if (!p) return;
    p++;
    while (*p == ' ' || *p == ':') p++;
    if (*p != '"') return;
    p++;
    size_t j = 0;
    for (; *p && j + 1 < cap; p++) {
        if (*p == '\\' && p[1]) { p++; out[j++] = *p; continue; }
        if (*p == '"') break;
        out[j++] = *p;
    }
    out[j] = 0;
}

int ingest_wikipedia(const char *title, const char *lang, const char *mem_path) {
    if (!lang || !lang[0]) lang = "en";
    char url[2048];
    snprintf(url, sizeof url,
        "https://%s.wikipedia.org/api/rest_v1/page/summary/%s", lang, title);
    char body[1 << 18];
    if (fetch_text(url, body, sizeof body, 15000) != 0) { fprintf(stderr, "wikipedia: fetch failed\n"); return 1; }
    char extract[4096], page_title[512], page_url[1024];
    jstr(body, "extract", extract, sizeof extract);
    jstr(body, "title", page_title, sizeof page_title);
    jstr(body, "content_urls", page_url, sizeof page_url);
    if (!extract[0]) { fprintf(stderr, "wikipedia: no extract\n"); return 1; }
    const char *u = page_url[0] ? page_url : url;
    store_page(mem_path, u, page_title, "text/html", extract, "wikipedia");
    printf("wikipedia: stored 1 record\n");
    return 0;
}

/* ---- Common Crawl ---- */
#ifdef HAVE_ZLIB
/* Inflate a gzip buffer. Returns malloc'd output (caller frees) and length. */
static unsigned char *gunzip(const unsigned char *in, size_t inlen, size_t *outlen) {
    z_stream strm;
    memset(&strm, 0, sizeof strm);
    if (inflateInit2(&strm, 16 + MAX_WBITS) != Z_OK) return NULL;
    size_t cap = inlen * 4 + 1024;
    unsigned char *out = malloc(cap);
    if (!out) { inflateEnd(&strm); return NULL; }
    strm.next_in = (Bytef *)in;
    strm.avail_in = (uInt)inlen;
    strm.next_out = out;
    strm.avail_out = (uInt)cap;
    int zr = inflate(&strm, Z_FINISH);
    if (zr != Z_STREAM_END && zr != Z_OK) { free(out); inflateEnd(&strm); return NULL; }
    *outlen = (size_t)(strm.total_out);
    inflateEnd(&strm);
    return out;
}

/* Parse a WARC response record into the HTTP body + content-type. */
static int warc_body(const unsigned char *w, size_t len, unsigned char **body, size_t *blen,
                     char *ctype, size_t ctsz) {
    ctype[0] = 0;
    const char *p = (const char *)w;
    const char *hdr_end = strstr(p, "\r\n\r\n");
    if (!hdr_end) return -1;
    const char *http = hdr_end + 4;
    const char *http_hdr_end = strstr(http, "\r\n\r\n");
    if (!http_hdr_end) return -1;
    /* content-type from HTTP headers */
    char hdrs[4096]; size_t hl = (size_t)(http_hdr_end - http);
    if (hl >= sizeof hdrs) hl = sizeof hdrs - 1;
    memcpy(hdrs, http, hl); hdrs[hl] = 0;
    const char *ct = strstr(hdrs, "Content-Type:");
    if (ct) {
        ct += 13;
        while (*ct == ' ') ct++;
        size_t j = 0;
        while (*ct && *ct != '\r' && *ct != '\n' && j + 1 < ctsz) ctype[j++] = *ct++;
        ctype[j] = 0;
    }
    const char *b = http_hdr_end + 4;
    size_t blen2 = (size_t)(len - (size_t)(b - (const char *)w));
    int chunked = strstr(hdrs, "Transfer-Encoding: chunked") != NULL;
    if (!chunked) { *body = (unsigned char *)b; *blen = blen2; return 0; }
    /* de-chunk into a malloc'd buffer */
    unsigned char *out = malloc(blen2 + 1);
    if (!out) return -1;
    size_t o = 0;
    const char *q = b;
    while (o < blen2) {
        char *he = strstr(q, "\r\n");
        if (!he) break;
        long sz = strtol(q, NULL, 16);
        if (sz <= 0) break;
        q = he + 2;
        if (o + (size_t)sz > blen2) sz = (long)(blen2 - o);
        memcpy(out + o, q, (size_t)sz);
        o += (size_t)sz;
        q += sz + 2;
    }
    *body = out;
    *blen = o;
    return 0;
}
#endif

/* Extract up to max quoted strings from a JSON array line, in order. */
static int json_strings(const char *s, char out[][1024], int max) {
    int n = 0;
    for (const char *p = s; *p && n < max;) {
        if (*p != '"') { p++; continue; }
        p++;
        size_t j = 0;
        for (; *p && j + 1 < 1024; p++) {
            if (*p == '\\' && p[1]) { p++; out[n][j++] = *p; continue; }
            if (*p == '"') break;
            out[n][j++] = *p;
        }
        out[n][j] = 0;
        n++;
        if (*p == '"') p++;
    }
    return n;
}

int ingest_commoncrawl(const char *pattern, int limit, const char *crawl, const char *mem_path) {
    if (limit <= 0) limit = 10;
    char crawlbuf[64] = "";
    if (crawl && crawl[0]) snprintf(crawlbuf, sizeof crawlbuf, "%s", crawl);
    else {
        char info[1 << 16];
        if (fetch_text("https://index.commoncrawl.org/collinfo.json", info, sizeof info, 15000) == 0) {
            jstr(info, "id", crawlbuf, sizeof crawlbuf);
        }
        if (!crawlbuf[0]) snprintf(crawlbuf, sizeof crawlbuf, "CC-MAIN-2025-30");
    }
    char cdx[2048];
    snprintf(cdx, sizeof cdx,
        "https://index.commoncrawl.org/%s-index?url=%s&output=json&limit=%d",
        crawlbuf, pattern, limit);
    char body[1 << 18];
    if (fetch_text(cdx, body, sizeof body, 20000) != 0) { fprintf(stderr, "cc: CDX fetch failed\n"); return 1; }
#ifndef HAVE_ZLIB
    fprintf(stderr, "cc: built without zlib; cannot read WARC (rebuild with zlib)\n");
    return 0;
#else
    int n = 0;
    char line[4096];
    const char *p = body;
    while (n < limit && *p) {
        const char *e = strchr(p, '\n');
        size_t ll = e ? (size_t)(e - p) : strlen(p);
        if (ll >= sizeof line) ll = sizeof line - 1;
        memcpy(line, p, ll); line[ll] = 0;
        p = e ? e + 1 : p + ll;
        char f[16][1024];
        int nf = json_strings(line, f, 16);
        if (nf < 9) continue;
        const char *url = f[2];
        const char *filename = f[8];
        long offset = strtol(f[7], NULL, 10);
        long length = strtol(f[6], NULL, 10);
        char wurl[2048];
        snprintf(wurl, sizeof wurl, "https://data.commoncrawl.org/%s", filename);
        fetch_result_t fr;
        char err[128] = {0};
        if (fetch_url_range(wurl, &fr, offset, offset + length - 1, 20000, length + 1024, NULL, err, sizeof err) != 0)
            continue;
        size_t rawlen = 0;
        unsigned char *raw = gunzip(fr.body, fr.body_len, &rawlen);
        fetch_result_free(&fr);
        if (!raw) continue;
        unsigned char *hbody = NULL; size_t hlen = 0; char ctype[128] = "text/html";
        if (warc_body(raw, rawlen, &hbody, &hlen, ctype, sizeof ctype) == 0 && hlen > 0) {
            extract_result_t er;
            int ps = 0; const char *pn = "";
            if (extract_content_ex(ctype, hbody, hlen, &er, &ps, &pn) == 0) {
                char text[8192]; size_t to = 0;
                for (size_t i = 0; i < er.passage_count && to + 1 < sizeof text; i++)
                    to += (size_t)snprintf(text + to, sizeof text - to, "%s ", er.passages[i]);
                store_page(mem_path, url, er.title ? er.title : url, ctype, text, "commoncrawl");
                extract_result_free(&er);
                n++;
            }
        }
        free(raw);
    }
    printf("cc: stored %d record(s) from %s\n", n, crawlbuf);
    return 0;
#endif
}