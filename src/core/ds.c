#define _GNU_SOURCE
#include "ds.h"
#include "db.h"
#include "collections.h"
#include "fetch.h"
#include "url.h"
#include "ms_compat.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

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

/* Store one metadata record as a searchable page + provenance. */
static int store_meta(const char *mem_path, const char *url, const char *title,
                      const char *text, const char *via) {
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
    pg.content_type = "application/json";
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

/* Extract a JSON string value (best-effort, flat). */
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

/* Extract text between <tag>..</tag> (first occurrence). */
static void xml_tag(const char *s, const char *tag, char *out, size_t cap) {
    out[0] = 0;
    char open[32], close[32];
    snprintf(open, sizeof open, "<%s>", tag);
    snprintf(close, sizeof close, "</%s>", tag);
    const char *a = strstr(s, open);
    if (!a) return;
    a += strlen(open);
    const char *b = strstr(a, close);
    if (!b) return;
    size_t l = (size_t)(b - a);
    if (l >= cap) l = cap - 1;
    memcpy(out, a, l);
    out[l] = 0;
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

int ds_arxiv(const char *query, int max, const char *mem_path) {
    if (max <= 0) max = 10;
    char url[2048];
    snprintf(url, sizeof url,
        "http://export.arxiv.org/api/query?search_query=all:%s&start=0&max_results=%d",
        query, max);
    char body[1 << 20];
    if (fetch_text(url, body, sizeof body, 15000) != 0) { fprintf(stderr, "arxiv: fetch failed\n"); return 1; }
    int n = 0;
    const char *p = body;
    while (n < max) {
        const char *e = strstr(p, "<entry>");
        if (!e) break;
        const char *end = strstr(e, "</entry>");
        if (!end) break;
        char block[8192]; size_t bl = (size_t)(end - e);
        if (bl >= sizeof block) bl = sizeof block - 1;
        memcpy(block, e, bl); block[bl] = 0;
        char title[512], summary[2048], id[1024];
        xml_tag(block, "title", title, sizeof title);
        xml_tag(block, "summary", summary, sizeof summary);
        xml_tag(block, "id", id, sizeof id);
        if (id[0]) { store_meta(mem_path, id, title, summary, "arxiv"); n++; }
        p = end + 8;
    }
    printf("arxiv: stored %d record(s)\n", n);
    return 0;
}

int ds_datagov(const char *query, int max, const char *mem_path) {
    if (max <= 0) max = 10;
    char url[2048];
    snprintf(url, sizeof url,
        "https://catalog.data.gov/api/3/action/package_search?q=%s&rows=%d", query, max);
    char body[1 << 20];
    if (fetch_text(url, body, sizeof body, 15000) != 0) { fprintf(stderr, "data.gov: fetch failed\n"); return 1; }
    int n = 0;
    const char *p = body;
    while (n < max) {
        const char *r = strstr(p, "\"title\":");
        if (!r) break;
        char title[512], notes[2048], curl[1024];
        jstr(r, "title", title, sizeof title);
        jstr(r, "notes", notes, sizeof notes);
        jstr(r, "url", curl, sizeof curl);
        if (title[0] && curl[0]) { store_meta(mem_path, curl, title, notes, "data.gov"); n++; }
        p = r + 8;
    }
    printf("data.gov: stored %d record(s)\n", n);
    return 0;
}

int ds_oai(const char *base, const char *set, const char *prefix, const char *mem_path) {
    if (!prefix || !prefix[0]) prefix = "oai_dc";
    char url[2048];
    if (set && set[0])
        snprintf(url, sizeof url, "%s?verb=ListRecords&metadataPrefix=%s&set=%s", base, prefix, set);
    else
        snprintf(url, sizeof url, "%s?verb=ListRecords&metadataPrefix=%s", base, prefix);
    char body[1 << 20];
    if (fetch_text(url, body, sizeof body, 15000) != 0) { fprintf(stderr, "oai: fetch failed\n"); return 1; }
    int n = 0;
    const char *p = body;
    while (n < 100) {
        const char *r = strstr(p, "<record>");
        if (!r) break;
        const char *end = strstr(r, "</record>");
        if (!end) break;
        char block[8192]; size_t bl = (size_t)(end - r);
        if (bl >= sizeof block) bl = sizeof block - 1;
        memcpy(block, r, bl); block[bl] = 0;
        char ident[1024], title[512];
        xml_tag(block, "identifier", ident, sizeof ident);
        xml_tag(block, "title", title, sizeof title);
        if (ident[0]) { store_meta(mem_path, ident, title, title, "oai"); n++; }
        p = end + 9;
    }
    printf("oai: stored %d record(s)\n", n);
    return 0;
}

int ds_github(const char *repo, const char *path, const char *mem_path) {
    char url[2048];
    if (path && path[0])
        snprintf(url, sizeof url, "https://raw.githubusercontent.com/%s/%s", repo, path);
    else
        snprintf(url, sizeof url, "https://raw.githubusercontent.com/%s/HEAD/README.md", repo);
    char body[1 << 20];
    if (fetch_text(url, body, sizeof body, 15000) != 0) { fprintf(stderr, "github: fetch failed\n"); return 1; }
    store_meta(mem_path, url, repo, body, "github");
    printf("github: stored 1 record\n");
    return 0;
}