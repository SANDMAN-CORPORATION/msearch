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

/* Resolve host and pin to the first acceptable public address.
   Fills `resolve` (host:port:ip) for CURLOPT_RESOLVE. Returns 0 ok, -1 on failure. */
static int resolve_and_pin(const char *host, const char *scheme, int port,
                            char *resolve, size_t rcap,
                            char *err, size_t errsz) {
    if (port <= 0) port = (strcmp(scheme, "https") == 0) ? 443 : 80;
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0) {
        snprintf(err, errsz, "dns failed"); return -1;
    }
    int pinned = 0;
    for (struct addrinfo *p = res; p; p = p->ai_next) {
        char ip[64];
        if (ssrf_addr_blocked(p->ai_addr)) continue;
        if (p->ai_family == AF_INET) {
            inet_ntop(AF_INET, &((struct sockaddr_in *)p->ai_addr)->sin_addr, ip, sizeof ip);
        } else if (p->ai_family == AF_INET6) {
            inet_ntop(AF_INET6, &((struct sockaddr_in6 *)p->ai_addr)->sin6_addr, ip, sizeof ip);
        } else continue;
        snprintf(resolve, rcap, "%s:%d:%s", host, port, ip);
        pinned = 1; break;
    }
    freeaddrinfo(res);
    if (!pinned) { snprintf(err, errsz, "no public address for %s", host); return -1; }
    return 0;
}

/* Redirect policy (pure, no network): validates a redirect hop before connecting.
   Returns 0 if allowed, -1 with a message otherwise. */
int redirect_scheme_allowed(const char *orig_scheme, const char *new_scheme,
                           int allow_downgrade) {
    if (strcmp(new_scheme, "http") != 0 && strcmp(new_scheme, "https") != 0) return -1;
    if (strcmp(orig_scheme, "https") == 0 && strcmp(new_scheme, "http") == 0) {
        return allow_downgrade ? 0 : -1;
    }
    return 0;
}

/* Redirect hop policy (pure, no network). Same-host only: the redirect
   target host must be present and equal (case-insensitive) to the origin
   host. Also enforces the redirect count budget and validates the scheme.
   Scheme downgrade is checked by redirect_scheme_allowed(); the target's
   address safety is enforced by ssrf_host_allowed() right after this call. */
int redirect_policy_check(const char *orig_host, const char *scheme,
                          const char *host, int redirects_left,
                          char *err, size_t errsz) {
    if (!host || !host[0] || !orig_host || !orig_host[0]) {
        snprintf(err, errsz, "redirect missing host"); return -1;
    }
    if (strcasecmp(orig_host, host) != 0) {
        snprintf(err, errsz, "cross-host redirect rejected"); return -1;
    }
    if (!scheme || (strcmp(scheme, "http") != 0 && strcmp(scheme, "https") != 0)) {
        snprintf(err, errsz, "unsupported redirect scheme"); return -1;
    }
    if (redirects_left <= 0) {
        snprintf(err, errsz, "too many redirects"); return -1;
    }
    return 0;
}

static int do_fetch(const char *url, fetch_result_t *out,
              long timeout_ms, size_t max_bytes,
              volatile int *cancel, char *err, size_t errsz,
              long range_start, long range_end,
              const char *etag_in, const char *lm_in) {
    memset(out, 0, sizeof *out);
    if (max_bytes == 0) max_bytes = 4u * 1024u * 1024u;

    buf_t b = {0}; b.max = max_bytes;
    hdr_t hdr; memset(&hdr, 0, sizeof hdr);

    char cur_url[2048];
    snprintf(cur_url, sizeof cur_url, "%s", url);
    char orig_host[256] = {0};
    char orig_scheme[16] = {0};
    int first = 1, redirects_left = 5;
    long status = 0;
    char ctype[128] = {0};
    char eff_url[2048] = {0};

    for (;;) {
        /* Parse + validate scheme/host of the current hop. */
        CURLU *u = curl_url();
        if (!u) { snprintf(err, errsz, "url parse failed"); return -1; }
        if (curl_url_set(u, CURLUPART_URL, cur_url, 0) != CURLUE_OK) {
            curl_url_cleanup(u); snprintf(err, errsz, "malformed url"); return -1;
        }
    char scheme[16] = {0}, host[256] = {0}, portbuf[16] = {0};
    char *hs = NULL, *hh = NULL;
    if (curl_url_get(u, CURLUPART_SCHEME, &hs, 0) == CURLUE_OK && hs) { snprintf(scheme, sizeof scheme, "%s", hs); curl_free(hs); }
    if (curl_url_get(u, CURLUPART_HOST, &hh, 0) == CURLUE_OK && hh) { snprintf(host, sizeof host, "%s", hh); curl_free(hh); }
#ifdef CURLUPART_PORT
    char *hp = NULL;
    if (curl_url_get(u, CURLUPART_PORT, &hp, 0) == CURLUE_OK && hp) { snprintf(portbuf, sizeof portbuf, "%s", hp); curl_free(hp); }
#endif
    curl_url_cleanup(u);
    if (strcmp(scheme, "http") != 0 && strcmp(scheme, "https") != 0) {
        snprintf(err, errsz, "unsupported scheme"); return -1;
    }
    if (!host[0]) { snprintf(err, errsz, "missing host"); return -1; }
    /* Reject URL userinfo (user:password@host). */
    {
        const char *p = strstr(cur_url, "://");
        if (p) {
            p += 3;
            const char *end = p;
            while (*end && *end != '/' && *end != '?' && *end != '#') end++;
            for (const char *q = p; q < end; q++) {
                if (*q == '@') { snprintf(err, errsz, "url userinfo not allowed"); return -1; }
            }
        }
    }
    if (first) { snprintf(orig_host, sizeof orig_host, "%s", host); snprintf(orig_scheme, sizeof orig_scheme, "%s", scheme); }

    /* SSRF: resolve and pin to first acceptable public address (every hop). */
    int port = portbuf[0] ? atoi(portbuf) : 0;
    char resolve[512] = {0};
    if (resolve_and_pin(host, scheme, port, resolve, sizeof resolve, err, errsz) != 0)
        return -1;

        buf_t hop = {0}; hop.max = max_bytes;
        CURL *c = curl_easy_init();
        if (!c) { snprintf(err, errsz, "curl init failed"); return -1; }
        curl_easy_setopt(c, CURLOPT_URL, cur_url);
        if (first && range_start >= 0) {
            char rng[64];
            snprintf(rng, sizeof rng, "%ld-%ld", range_start, range_end);
            curl_easy_setopt(c, CURLOPT_RANGE, rng);
        }
        curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, write_cb);
        curl_easy_setopt(c, CURLOPT_WRITEDATA, &hop);
        curl_easy_setopt(c, CURLOPT_HEADERFUNCTION, header_cb);
        curl_easy_setopt(c, CURLOPT_HEADERDATA, &hdr);
        curl_easy_setopt(c, CURLOPT_USERAGENT, "msearch/0.1");
        curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "gzip, deflate, br");
        curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, timeout_ms > 0 ? timeout_ms : 15000);
        /* No automatic redirect following: each hop is validated explicitly. */
        curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L);
        curl_easy_setopt(c, CURLOPT_MAXREDIRS, 0L);
#if LIBCURL_VERSION_NUM >= 0x075500
        curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS_STR, "http,https");
        curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
#else
        curl_easy_setopt(c, CURLOPT_REDIR_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
        curl_easy_setopt(c, CURLOPT_PROTOCOLS, CURLPROTO_HTTP | CURLPROTO_HTTPS);
#endif
        struct curl_slist *sl = NULL;
        sl = curl_slist_append(sl, resolve);
        /* Conditional validators apply only to the first request. */
        if (first && etag_in && etag_in[0]) { char h[300]; snprintf(h, sizeof h, "If-None-Match: %s", etag_in); sl = curl_slist_append(sl, h); }
        if (first && lm_in && lm_in[0]) { char h[300]; snprintf(h, sizeof h, "If-Modified-Since: %s", lm_in); sl = curl_slist_append(sl, h); }
        curl_easy_setopt(c, CURLOPT_RESOLVE, sl);

        CURLcode rc = curl_easy_perform(c);
        long st = 0;
        curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &st);
        char *ct = NULL;
        curl_easy_getinfo(c, CURLINFO_CONTENT_TYPE, &ct);
        char *eff = NULL;
        curl_easy_getinfo(c, CURLINFO_EFFECTIVE_URL, &eff);
        char *redir = NULL;
        curl_easy_getinfo(c, CURLINFO_REDIRECT_URL, &redir);
        /* Copy strings out before the handle is freed. */
        snprintf(ctype, sizeof ctype, "%s", ct ? ct : "");
        snprintf(eff_url, sizeof eff_url, "%s", eff ? eff : cur_url);
        char redir_url[2048] = {0};
        snprintf(redir_url, sizeof redir_url, "%s", redir ? redir : "");
        curl_slist_free_all(sl);
        curl_easy_cleanup(c);

        status = st;
        if (rc != CURLE_OK) { free(hop.data); snprintf(err, errsz, "fetch failed: %s", curl_easy_strerror(rc)); return -1; }
        if (cancel && *cancel) { free(hop.data); snprintf(err, errsz, "cancelled"); return -1; }

        /* Redirect: validate the target before connecting to it. */
        if (status >= 300 && status < 400 && redir_url[0]) {
            char rscheme[16] = {0}, rhost[256] = {0};
            CURLU *ru = curl_url();
            if (ru && curl_url_set(ru, CURLUPART_URL, redir_url, 0) == CURLUE_OK) {
                char *rhs = NULL, *rhh = NULL;
                if (curl_url_get(ru, CURLUPART_SCHEME, &rhs, 0) == CURLUE_OK && rhs) { snprintf(rscheme, sizeof rscheme, "%s", rhs); curl_free(rhs); }
                if (curl_url_get(ru, CURLUPART_HOST, &rhh, 0) == CURLUE_OK && rhh) { snprintf(rhost, sizeof rhost, "%s", rhh); curl_free(rhh); }
            }
            if (ru) curl_url_cleanup(ru);
            /* Scheme transition policy (HTTPS->HTTP downgrade gate). */
            int allow_down = 0;
            const char *envd = getenv("MSEARCH_ALLOW_HTTP_DOWNGRADE");
            if (envd && envd[0] && strcmp(envd, "0") != 0) allow_down = 1;
            if (redirect_scheme_allowed(orig_scheme, rscheme, allow_down) != 0) {
                free(hop.data); snprintf(err, errsz, "https to http downgrade rejected"); return -1;
            }
            /* Same-host + scheme + count policy (pure). */
            if (redirect_policy_check(orig_host, rscheme, rhost, redirects_left, err, errsz) != 0) {
                free(hop.data); return -1;
            }
            /* Per-hop SSRF re-validation of the redirect host. */
            char e2[128] = {0};
            if (ssrf_host_allowed(rhost, e2, sizeof e2) != 0) {
                free(hop.data); snprintf(err, errsz, "%s", e2[0] ? e2 : "redirect ssrf rejected"); return -1;
            }
            snprintf(cur_url, sizeof cur_url, "%s", redir_url);
            redirects_left--;
            first = 0;
            free(hop.data);
            continue;
        }

        /* Terminal hop: commit body. */
        b = hop;
        break;
    }

    /* 304 Not Modified: fresh copy, no body. */
    if (status == 304) {
        free(b.data);
        out->final_url = strdup(url);
        out->status_code = 304;
        out->etag = strdup(hdr.etag);
        out->last_modified = strdup(hdr.last_modified);
        return 0;
    }

    char canon[1024];
    if (url_canonicalize(eff_url[0] ? eff_url : url, canon, sizeof canon) != 0)
        snprintf(canon, sizeof canon, "%s", eff_url[0] ? eff_url : url);

    out->final_url = strdup(canon);
    out->status_code = status;
    out->content_type = normalize_media_type(ctype[0] ? ctype : NULL);
    /* NUL-terminate the body so text consumers (extract_links/extract_loc)
       can safely treat it as a C string; length-based consumers unaffected. */
    if (!b.data) { b.data = malloc(1); if (b.data) b.cap = 1; }
    else if (b.len + 1 > b.cap) {
        unsigned char *np = realloc(b.data, b.len + 1);
        if (np) { b.data = np; b.cap = b.len + 1; }
    }
    if (b.data && b.len < b.cap) b.data[b.len] = 0;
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
static int fetch_cond_curl(const char *url, const char *etag, const char *lm,
                           fetch_result_t *out, long timeout_ms, size_t max_bytes,
                           volatile int *cancel, char *err, size_t errsz);
/* Adapter: route conditional fetches through the plain fake-fetcher seam. */
static int fetch_cond_via_ops(const char *url, const char *etag, const char *lm,
                              fetch_result_t *out, long timeout_ms, size_t max_bytes,
                              volatile int *cancel, char *err, size_t errsz) {
    (void)etag; (void)lm;
    return g_fetch(url, out, timeout_ms, max_bytes, cancel, err, errsz);
}
static fetch_cond_fn_t g_fetch_cond = fetch_cond_curl;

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

void fetch_set_ops(fetch_fn_t fn) {
    g_fetch = fn ? fn : fetch_url_curl;
    /* The crawler fetches pages via fetch_url_cond; route that through the
       same seam so a fake fetcher covers the whole crawl path. An explicit
       fetch_cond_set_ops() after this still wins. */
    if (fn) g_fetch_cond = fetch_cond_via_ops;
    else if (g_fetch_cond == fetch_cond_via_ops) g_fetch_cond = fetch_cond_curl;
}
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
int fetch_url_cond(const char *url, const char *etag, const char *last_modified,
                   fetch_result_t *out, long timeout_ms, size_t max_bytes,
                   volatile int *cancel, char *err, size_t errsz) {
    return g_fetch_cond(url, etag, last_modified, out, timeout_ms, max_bytes,
                        cancel, err, errsz);
}

void fetch_cond_set_ops(fetch_cond_fn_t fn) {
    g_fetch_cond = fn ? fn : fetch_cond_curl;
}