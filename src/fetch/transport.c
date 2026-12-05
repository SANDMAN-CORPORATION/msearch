#include "fetch.h"
#include "url.h"
#include "ms_compat.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

typedef struct { unsigned char *data; size_t len; size_t cap; size_t max; int overflow; } buf_t;

typedef struct { char etag[256]; char last_modified[64]; } hdr_t;

static size_t header_cb(char *buffer, size_t size, size_t nitems, void *userdata) {
    size_t n = size * nitems;
    hdr_t *h = (hdr_t *)userdata;
    if (n > 5 && strncasecmp(buffer, "ETag:", 5) == 0) {
        const char *v = buffer + 5; while (*v == ' ') v++;
        size_t j = 0; while (v[j] && v[j] != '\r' && v[j] != '\n' && j + 1 < sizeof h->etag) { h->etag[j] = v[j]; j++; } h->etag[j] = 0;
    } else if (n > 14 && strncasecmp(buffer, "Last-Modified:", 14) == 0) {
        const char *v = buffer + 14; while (*v == ' ') v++;
        size_t j = 0; while (v[j] && v[j] != '\r' && v[j] != '\n' && j + 1 < sizeof h->last_modified) { h->last_modified[j] = v[j]; j++; } h->last_modified[j] = 0;
    }
    return n;
}

static size_t write_cb(char *ptr, size_t size, size_t nmemb, void *ud) {
    buf_t *b = ud;
    size_t n = size * nmemb;
    if (b->len + n > b->max) n = b->max - b->len;
    if (n == 0) return 0;
    if (b->len + n > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 8192;
        while (nc < b->len + n) nc *= 2;
        unsigned char *p = realloc(b->data, nc);
        if (!p) return 0;
        b->data = p; b->cap = nc;
    }
    memcpy(b->data + b->len, ptr, n);
    b->len += n;
    return n;
}

static const char *fnv1a_hex(const unsigned char *s, size_t n, char out[17]) {
    unsigned long long h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) { h ^= s[i]; h *= 1099511628211ULL; }
    snprintf(out, 17, "%016llx", h);
    return out;
}

static char *normalize_media_type(const char *ct) {
    if (!ct) return NULL;
    char buf[128]; size_t j = 0;
    for (const char *p = ct; *p && j < sizeof buf - 1; p++) {
        if (*p == ';') break;
        if (*p != ' ' && *p != '\t') buf[j++] = (char)tolower((unsigned char)*p);
    }
    buf[j] = 0;
    return j ? strdup(buf) : NULL;
}

static int do_fetch(const char *url, fetch_result_t *out,
              long timeout_ms, size_t max_bytes,
              volatile int *cancel, char *err, size_t errsz,
              long range_start, long range_end,
              const char *etag_in, const char *lm_in) {
    memset(out, 0, sizeof *out);
    if (max_bytes == 0) max_bytes = 4u * 1024u * 1024u;

    /* Parse + validate scheme/host via libcurl URL API. */
    CURLU *u = curl_url();
    if (!u) { snprintf(err, errsz, "url parse failed"); return -1; }
    if (curl_url_set(u, CURLUPART_URL, url, 0) != CURLUE_OK) {
        curl_url_cleanup(u); snprintf(err, errsz, "malformed url"); return -1;
    }
    char scheme[16] = {0}, host[256] = {0};
    char *hs = NULL, *hh = NULL;
    if (curl_url_get(u, CURLUPART_SCHEME, &hs, 0) == CURLUE_OK && hs) { snprintf(scheme, sizeof scheme, "%s", hs); curl_free(hs); }
    if (curl_url_get(u, CURLUPART_HOST, &hh, 0) == CURLUE_OK && hh) { snprintf(host, sizeof host, "%s", hh); curl_free(hh); }
    curl_url_cleanup(u);
    if (strcmp(scheme, "http") != 0 && strcmp(scheme, "https") != 0) {
        snprintf(err, errsz, "unsupported scheme"); return -1;
    }
    if (!host[0]) { snprintf(err, errsz, "missing host"); return -1; }

    /* SSRF: resolve and pin to first acceptable public address. */
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0) {
        snprintf(err, errsz, "dns failed"); return -1;
    }
    char resolve[512] = {0};
    int pinned = 0;
    for (struct addrinfo *p = res; p; p = p->ai_next) {
        char ip[64];
        if (p->ai_family == AF_INET) {
            unsigned int a = ntohl(((struct sockaddr_in *)p->ai_addr)->sin_addr.s_addr);
            unsigned int b1 = (a>>24)&0xff, b2=(a>>16)&0xff;
            int blocked = (a==0x7f000001u)||b1==10||(b1==172&&b2>=16&&b2<=31)||
                          (b1==192&&b2==168)||(b1==169&&b2==254)||b1==0;
            if (blocked) continue;
            inet_ntop(AF_INET, &((struct sockaddr_in *)p->ai_addr)->sin_addr, ip, sizeof ip);
        } else if (p->ai_family == AF_INET6) {
            struct in6_addr *a6 = &((struct sockaddr_in6 *)p->ai_addr)->sin6_addr;
            static const unsigned char lo[16]={0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1};
            static const unsigned char ll[16]={0xfe,0x80,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
            if (memcmp(&a6->s6_addr,lo,16)==0) continue;
            if (memcmp(&a6->s6_addr,ll,2)==0) continue;
            if ((a6->s6_addr[0]&0xfe)==0xfc) continue;
            inet_ntop(AF_INET6, a6, ip, sizeof ip);
        } else continue;
        snprintf(resolve, sizeof resolve, "%s:%s:%s",
                 host, strcmp(scheme,"https")==0?"443":"80", ip);
        pinned = 1; break;
    }
    freeaddrinfo(res);
    if (!pinned) { snprintf(err, errsz, "no public address for %s", host); return -1; }

    buf_t b = {0}; b.max = max_bytes;
    CURL *c = curl_easy_init();
    if (!c) { snprintf(err, errsz, "curl init failed"); return -1; }
    curl_easy_setopt(c, CURLOPT_URL, url);
    if (range_start >= 0) {
        char rng[64];
        snprintf(rng, sizeof rng, "%ld-%ld", range_start, range_end);
        curl_easy_setopt(c, CURLOPT_RANGE, rng);
    }
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
    hdr_t hdr; memset(&hdr, 0, sizeof hdr);
    curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, header_cb);
    curl_easy_setopt(c, CURLOPT_HEADERDATA, &hdr);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "msearch/0.1");
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "gzip, deflate, br");
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, timeout_ms > 0 ? timeout_ms : 15000);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_MAXREDIRS, 5L);
#if LIBCURL_VERSION_NUM >= 0x075500
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
#else
    curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
#endif
    /* Pin the connection to the validated address via a resolve slist. */
    struct curl_slist *sl = NULL;
    sl = curl_slist_append(sl, resolve);
    if (etag_in && etag_in[0]) { char h[300]; snprintf(h, sizeof h, "If-None-Match: %s", etag_in); sl = curl_slist_append(sl, h); }
    if (lm_in && lm_in[0]) { char h[300]; snprintf(h, sizeof h, "If-Modified-Since: %s", lm_in); sl = curl_slist_append(sl, h); }
    curl_easy_setopt(c, CURLOPT_RESOLVE, sl);

    CURLcode rc = curl_easy_perform(c);
    long status = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    char *ct = NULL;
    curl_easy_getinfo(c, CURLINFO_CONTENT_TYPE, &ct);
    char *eff = NULL;
    curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &eff);
    curl_slist_free_all(sl);
    curl_easy_cleanup(c);

    if (rc != CURLE_OK) { free(b.data); snprintf(err, errsz, "fetch failed: %s", curl_easy_strerror(rc)); return -1; }
    if (cancel && *cancel) { free(b.data); snprintf(err, errsz, "cancelled"); return -1; }

    /* 304 Not Modified: fresh copy, no body. */
    if (status == 304) {
        free(b.data);
        out->final_url = strdup(url);
        out->status_code = 304;
        out->etag = strdup(hdr.etag);
        out->last_modified = strdup(hdr.last_modified);
        return 0;
    }

    /* Post-fetch: reject cross-host redirect (M2 same-host policy). */
    if (eff && eff[0]) {
        CURLU *u2 = curl_url();
        if (u2 && curl_url_set(u2, CURLUPART_URL, eff, 0) == CURLUE_OK) {
            char h2[256] = {0};
            char *hh2 = NULL;
            if (curl_url_get(u2, CURLUPART_HOST, &hh2, 0) == CURLUE_OK && hh2) { snprintf(h2, sizeof h2, "%s", hh2); curl_free(hh2); }
            if (h2[0] && strcasecmp(h2, host) != 0) {
                curl_url_cleanup(u2); free(b.data);
                snprintf(err, errsz, "cross-host redirect rejected");
                return -1;
            }
            /* Per-hop SSRF: re-validate the effective host (covers same-host
               redirects that resolve to a private address). */
            if (h2[0] && ssrf_host_allowed(h2, err, errsz) != 0) {
                curl_url_cleanup(u2); free(b.data);
                return -1;
            }
            curl_url_cleanup(u2);
        }
    }

    char canon[1024];
    if (url_canonicalize(eff && eff[0] ? eff : url, canon, sizeof canon) != 0)
        snprintf(canon, sizeof canon, "%s", eff && eff[0] ? eff : url);

    out->final_url = strdup(canon);
    out->status_code = status;
    out->content_type = normalize_media_type(ct);
    out->body = b.data;
    out->body_len = b.len;
    char hash[17]; fnv1a_hex(b.data, b.len, hash);
    out->content_hash = strdup(hash);
    out->etag = strdup(hdr.etag);
    out->last_modified = strdup(hdr.last_modified);
    return 0;
}

void fetch_result_free(fetch_result_t *r) {
    if (!r) return;
    free(r->final_url); free(r->title); free(r->content_type);
    free(r->body); free(r->content_hash); free(r->etag); free(r->last_modified);
    memset(r, 0, sizeof *r);
}

/* ---- test seam: dispatch through an installable fetcher ---- */
static int fetch_url_curl(const char *url, fetch_result_t *out,
                          long timeout_ms, size_t max_bytes,
                          volatile int *cancel, char *err, size_t errsz);
static int fetch_url_range_curl(const char *url, fetch_result_t *out,
                                long range_start, long range_end, long timeout_ms,
                                size_t max_bytes, volatile int *cancel,
                                char *err, size_t errsz);
static fetch_fn_t g_fetch = fetch_url_curl;
static fetch_range_fn_t g_fetch_range = fetch_url_range_curl;

static int fetch_url_curl(const char *url, fetch_result_t *out,
              long timeout_ms, size_t max_bytes,
              volatile int *cancel, char *err, size_t errsz) {
    return do_fetch(url, out, timeout_ms, max_bytes, cancel, err, errsz, -1, -1, NULL, NULL);
}

static int fetch_url_range_curl(const char *url, fetch_result_t *out,
              long range_start, long range_end, long timeout_ms, size_t max_bytes,
              volatile int *cancel, char *err, size_t errsz) {
    return do_fetch(url, out, timeout_ms, max_bytes, cancel, err, errsz,
                    range_start, range_end, NULL, NULL);
}

int fetch_url(const char *url, fetch_result_t *out,
              long timeout_ms, size_t max_bytes,
              volatile int *cancel, char *err, size_t errsz) {
    return g_fetch(url, out, timeout_ms, max_bytes, cancel, err, errsz);
}

void fetch_set_ops(fetch_fn_t fn) { g_fetch = fn ? fn : fetch_url_curl; }
fetch_fn_t fetch_get_ops(void) { return g_fetch; }

int fetch_url_range(const char *url, fetch_result_t *out,
                    long range_start, long range_end, long timeout_ms, size_t max_bytes,
                    volatile int *cancel, char *err, size_t errsz) {
    return g_fetch_range(url, out, range_start, range_end, timeout_ms, max_bytes,
                         cancel, err, errsz);
}

void fetch_range_set_ops(fetch_range_fn_t fn) {
    g_fetch_range = fn ? fn : fetch_url_range_curl;
}

static int fetch_cond_curl(const char *url, const char *etag, const char *lm,
                           fetch_result_t *out, long timeout_ms, size_t max_bytes,
                           volatile int *cancel, char *err, size_t errsz) {
    return do_fetch(url, out, timeout_ms, max_bytes, cancel, err, errsz, -1, -1, etag, lm);
}
static fetch_cond_fn_t g_fetch_cond = fetch_cond_curl;

int fetch_url_cond(const char *url, const char *etag, const char *last_modified,
                   fetch_result_t *out, long timeout_ms, size_t max_bytes,
                   volatile int *cancel, char *err, size_t errsz) {
    return g_fetch_cond(url, etag, last_modified, out, timeout_ms, max_bytes,
                        cancel, err, errsz);
}

void fetch_cond_set_ops(fetch_cond_fn_t fn) {
    g_fetch_cond = fn ? fn : fetch_cond_curl;
}