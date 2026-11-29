#include "search_provider.h"
#include "ms_log.h"
#include "jsmn.h"
#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

#define SEARXNG_DEFAULT_TIMEOUT_MS 15000L
#define SEARXNG_MAX_Q_CHARS        400

typedef struct {
    char *base_url;
    char *token;
} searxng_cfg_t;

static int tok_eq(const char *js, const jsmntok_t *t, const char *s) {
    int n = t->end - t->start;
    return (int)strlen(s) == n && memcmp(js + t->start, s, (size_t)n) == 0;
}
static char *tok_dup(const char *js, const jsmntok_t *t) {
    int n = t->end - t->start;
    if (n < 0) return NULL;
    char *s = malloc((size_t)n + 1);
    if (!s) return NULL;
    memcpy(s, js + t->start, (size_t)n);
    s[n] = 0;
    return s;
}
static int skip_value(const jsmntok_t *T, int n, int i) {
    if (i < 0 || i >= n) return i;
    jsmntype_t ty = T[i].type;
    if (ty == JSMN_STRING || ty == JSMN_PRIMITIVE) return i + 1;
    int k = i + 1;
    if (ty == JSMN_ARRAY) {
        for (int j = 0; j < T[i].size; j++) k = skip_value(T, n, k);
        return k;
    }
    if (ty == JSMN_OBJECT) {
        for (int j = 0; j < T[i].size; j++) { k++; k = skip_value(T, n, k); }
        return k;
    }
    return i + 1;
}
static int find_key(const char *js, const jsmntok_t *T, int n,
                    int obj, const char *key) {
    if (obj < 0 || obj >= n || T[obj].type != JSMN_OBJECT) return -1;
    int i = obj + 1;
    for (int p = 0; p < T[obj].size && i + 1 < n; p++) {
        if (T[i].type != JSMN_STRING) return -1;
        if (tok_eq(js, &T[i], key)) return i + 1;
        i = skip_value(T, n, i + 1);
    }
    return -1;
}

static int searxng_parse(const char *json, size_t len,
                         search_sink_fn sink, void *sink_ctx,
                         size_t *count_out) {
    if (count_out) *count_out = 0;
    if (!json) return -1;

    enum { MAXTOK = 8192 };
    jsmntok_t *T = malloc(MAXTOK * sizeof *T);
    if (!T) return -1;

    jsmn_parser p; jsmn_init(&p);
    int n = jsmn_parse(&p, json, len, T, MAXTOK);
    if (n < 0 || n == 0 || T[0].type != JSMN_OBJECT) { free(T); return -1; }

    int r = find_key(json, T, n, 0, "results");
    if (r < 0 || T[r].type != JSMN_ARRAY) { free(T); return 0; }

    int i = r + 1;
    size_t rank = 0;
    int rc = 0;
    for (int k = 0; k < T[r].size; k++) {
        if (i >= n) break;
        if (T[i].type != JSMN_OBJECT) { i = skip_value(T, n, i); continue; }

        int ui = find_key(json, T, n, i, "url");
        int ti = find_key(json, T, n, i, "title");
        int ci = find_key(json, T, n, i, "content");

        if (ui >= 0 && ti >= 0 &&
            T[ui].type == JSMN_STRING && T[ti].type == JSMN_STRING) {
            char *url   = tok_dup(json, &T[ui]);
            char *title = tok_dup(json, &T[ti]);
            char *desc  = (ci >= 0 && T[ci].type == JSMN_STRING)
                              ? tok_dup(json, &T[ci]) : NULL;
            if (!url || !title) { free(url); free(title); free(desc); rc = -1; break; }
            search_result_t sr;
            sr.url = url;
            sr.title = title;
            sr.snippet = desc ? desc : "";
            sr.provider_rank = (int)(++rank);
            sr.published_at = 0;
            int s = sink(sink_ctx, &sr);
            free(url); free(title); free(desc);
            if (s != 0) { rc = -1; break; }
        }
        i = skip_value(T, n, i);
    }
    free(T);
    if (count_out) *count_out = rank;
    return rc;
}

typedef struct {
    char  *buf;
    size_t len, cap, limit;
    int    overflow;
    const volatile int *cancel;
} rbuf_t;

static size_t wr_cb(char *p, size_t s, size_t n, void *ud) {
    rbuf_t *b = ud;
    size_t need = s * n;
    if (b->cancel && *b->cancel) return 0;
    if (b->limit && b->len + need > b->limit) { b->overflow = 1; return 0; }
    if (b->len + need + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 4096;
        while (nc < b->len + need + 1) nc *= 2;
        char *nb = realloc(b->buf, nc);
        if (!nb) return 0;
        b->buf = nb; b->cap = nc;
    }
    memcpy(b->buf + b->len, p, need);
    b->len += need;
    b->buf[b->len] = 0;
    return need;
}
static int prog_cb(void *ud, curl_off_t a, curl_off_t b,
                   curl_off_t c, curl_off_t d) {
    (void)a;(void)b;(void)c;(void)d;
    const volatile int *f = ud;
    return (f && *f) ? 1 : 0;
}
static void set_err(search_provider_t *p, const char *c,
                    const char *m, int r) {
    p->err_component = "search"; p->err_code = c;
    p->err_message = m; p->err_retryable = r;
}
static void map_http(search_provider_t *p, long s) {
    switch (s) {
    case 400: case 422: set_err(p, "provider_request_invalid", "provider rejected the request", 0); break;
    case 401:           set_err(p, "authentication_failed", "searxng auth rejected", 0); break;
    case 403:           set_err(p, "provider_forbidden", "searxng denied access", 0); break;
    case 429:           set_err(p, "rate_limited", "searxng rate limit", 1); break;
    default:
        if (s >= 500) set_err(p, "provider_server_error", "searxng server error", 1);
        else          set_err(p, "invalid_response", "unexpected HTTP status", 0);
    }
}
static void map_curl(search_provider_t *p, CURLcode rc) {
    switch (rc) {
    case CURLE_OPERATION_TIMEDOUT: set_err(p, "timeout", "request timed out", 1); break;
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_CONNECT:    set_err(p, "network_failure", "could not reach searxng", 1); break;
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_PEER_FAILED_VERIFICATION:
        set_err(p, "tls_failure", "TLS verification failed", 0); break;
    case CURLE_ABORTED_BY_CALLBACK:set_err(p, "cancelled", "transfer aborted", 0); break;
    default:                       set_err(p, "network_failure", "network error", 1);
    }
}

static char *build_url(searxng_cfg_t *cfg, const char *q) {
    CURL *eh = curl_easy_init();
    if (!eh) return NULL;
    char *eq = curl_easy_escape(eh, q, 0);
    curl_easy_cleanup(eh);
    if (!eq) return NULL;
    size_t need = strlen(cfg->base_url) + strlen(eq) + 128;
    char *u = malloc(need);
    if (u)
        snprintf(u, need, "%s/search?q=%s&format=json&safesearch=0",
                 cfg->base_url, eq);
    curl_free(eq);
    return u;
}

static int searxng_execute(search_provider_t *p, const search_request_t *req,
                           search_sink_fn sink, void *ctx) {
    searxng_cfg_t *cfg = p->ctx;
    p->err_component = NULL; p->err_code = NULL;
    p->err_message = NULL;   p->err_retryable = 0;
    p->last_response_bytes = 0;

    if (!cfg->base_url || !cfg->base_url[0]) {
        set_err(p, "provider_config_invalid",
                "MSEARCH_SEARXNG_URL not set", 0);
        return -1;
    }
    if (!req->text || !req->text[0]) {
        set_err(p, "provider_request_invalid", "empty query", 0); return -1;
    }
    if (strlen(req->text) > SEARXNG_MAX_Q_CHARS) {
        set_err(p, "provider_request_invalid", "query too long", 0); return -1;
    }
    if (req->max_results == 0) {
        set_err(p, "provider_request_invalid", "max_results must be >= 1", 0);
        return -1;
    }

    char *url = build_url(cfg, req->text);
    if (!url) { set_err(p, "internal_error", "url build failed", 0); return -1; }

    CURL *eh = curl_easy_init();
    if (!eh) { free(url); set_err(p, "internal_error", "curl init failed", 0); return -1; }

    rbuf_t rb; memset(&rb, 0, sizeof rb);
    rb.limit = req->max_response_bytes;
    rb.cancel = req->cancel;

    struct curl_slist *hdrs = NULL;
    hdrs = curl_slist_append(hdrs, "Accept: application/json");
    if (cfg->token && cfg->token[0]) {
        char a[512];
        snprintf(a, sizeof a, "Authorization: Bearer %s", cfg->token);
        hdrs = curl_slist_append(hdrs, a);
    }

    long tmo = req->timeout_ms > 0 ? req->timeout_ms : SEARXNG_DEFAULT_TIMEOUT_MS;
    curl_easy_setopt(eh, CURLOPT_URL, url);
    curl_easy_setopt(eh, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(eh, CURLOPT_WRITEFUNCTION, wr_cb);
    curl_easy_setopt(eh, CURLOPT_WRITEDATA, &rb);
    curl_easy_setopt(eh, CURLOPT_USERAGENT, "msearch/0.1");
    curl_easy_setopt(eh, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(eh, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(eh, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(eh, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(eh, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(eh, CURLOPT_TIMEOUT_MS, tmo);
    curl_easy_setopt(eh, CURLOPT_CONNECTTIMEOUT_MS, tmo < 5000 ? tmo : 5000);
    curl_easy_setopt(eh, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(eh, CURLOPT_XFERINFOFUNCTION, prog_cb);
    curl_easy_setopt(eh, CURLOPT_XFERINFODATA, (void *)req->cancel);

    CURLcode crc = curl_easy_perform(eh);
    long status = 0;
    curl_easy_getinfo(eh, CURLINFO_RESPONSE_CODE, &status);
    p->last_response_bytes = rb.len;

    int ret = 0;
    if (crc != CURLE_OK) {
        if (rb.overflow)                    set_err(p, "response_too_large", "response exceeded byte budget", 0);
        else if (req->cancel && *req->cancel) set_err(p, "cancelled", "cancelled by signal", 0);
        else                                map_curl(p, crc);
        ret = -1;
    } else if (status < 200 || status >= 300) {
        map_http(p, status); ret = -1;
    } else {
        size_t nres = 0;
        if (searxng_parse(rb.buf ? rb.buf : "", rb.len, sink, ctx, &nres) != 0) {
            set_err(p, "invalid_response", "could not parse searxng JSON", 0);
            ret = -1;
        } else {
            LOGI("searxng: HTTP %ld, %zu bytes, %zu results\n", status, rb.len, nres);
        }
    }

    curl_slist_free_all(hdrs);
    curl_easy_cleanup(eh);
    free(rb.buf);
    free(url);
    return ret;
}

static void searxng_close(search_provider_t *p) {
    if (!p) return;
    searxng_cfg_t *cfg = p->ctx;
    if (cfg) { free(cfg->base_url); free(cfg->token); free(cfg); }
    free(p);
}

search_provider_t *search_provider_searxng(void) {
    searxng_cfg_t *cfg = calloc(1, sizeof *cfg);
    if (!cfg) return NULL;
    const char *u = getenv("MSEARCH_SEARXNG_URL");
    cfg->base_url = (u && u[0]) ? strdup(u) : NULL;
    const char *t = getenv("MSEARCH_SEARXNG_TOKEN");
    cfg->token = (t && t[0]) ? strdup(t) : NULL;

    search_provider_t *p = calloc(1, sizeof *p);
    if (!p) {
        free(cfg->base_url); free(cfg->token); free(cfg);
        return NULL;
    }
    p->name = "searxng";
    p->execute = searxng_execute;
    p->close = searxng_close;
    p->ctx = cfg;
    if (!cfg->base_url)
        LOGI("searxng: MSEARCH_SEARXNG_URL not set; execute() will fail\n");
    return p;
}