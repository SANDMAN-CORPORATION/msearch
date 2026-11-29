#include "search_brave.h"
#include "ms_log.h"
#include "jsmn.h"
#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

#define BRAVE_ENDPOINT       "https://api.search.brave.com/res/v1/web/search"
#define BRAVE_MAX_COUNT      20
#define BRAVE_MAX_Q_CHARS    600
#define BRAVE_MAX_Q_WORDS    75
#define BRAVE_DEFAULT_TIMEOUT_MS 15000L

typedef struct {
    char *api_key;
    char *country;
    char *search_lang;
    char *api_version;
} brave_cfg_t;

/* ---------- jsmn helpers (self-contained; provider-local by design) ---------- */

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

/* OBJECT: size = pair count (2 tokens each). ARRAY: size = element count. */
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

/* ---------- response parsing (Level 1) ---------- */

int brave_parse_response(const char *json, size_t len,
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

    int web = find_key(json, T, n, 0, "web");
    if (web < 0 || T[web].type != JSMN_OBJECT) { free(T); return 0; }

    int results = find_key(json, T, n, web, "results");
    if (results < 0 || T[results].type != JSMN_ARRAY) { free(T); return 0; }

    int i = results + 1;
    size_t rank = 0;
    int rc = 0;

    for (int k = 0; k < T[results].size; k++) {
        if (i >= n) break;
        if (T[i].type != JSMN_OBJECT) { i = skip_value(T, n, i); continue; }

        int ti = find_key(json, T, n, i, "title");
        int ui = find_key(json, T, n, i, "url");
        int di = find_key(json, T, n, i, "description");

        /* title and url are required strings (M1 §14). */
        if (ti >= 0 && ui >= 0 &&
            T[ti].type == JSMN_STRING && T[ui].type == JSMN_STRING) {
            char *url   = tok_dup(json, &T[ui]);
            char *title = tok_dup(json, &T[ti]);
            char *desc  = (di >= 0 && T[di].type == JSMN_STRING)
                              ? tok_dup(json, &T[di]) : NULL;
            if (!url || !title) { free(url); free(title); free(desc); rc = -1; break; }

            search_result_t r;
            r.url = url;
            r.title = title;
            r.snippet = desc ? desc : "";
            r.provider_rank = (int)(++rank);
            r.published_at = 0;              /* M1 §15: no date inference */
            int sr = sink(sink_ctx, &r);
            free(url); free(title); free(desc);
            if (sr != 0) { rc = -1; break; }
        }
        i = skip_value(T, n, i);
    }

    free(T);
    if (count_out) *count_out = rank;
    return rc;
}

/* ---------- transport ---------- */

typedef struct {
    char  *buf;
    size_t len;
    size_t cap;
    size_t limit;      /* 0 = unlimited */
    int    overflow;
    const volatile int *cancel;
} resp_buf_t;

static size_t write_cb(char *ptr, size_t size, size_t nmemb, void *ud) {
    resp_buf_t *b = ud;
    size_t n = size * nmemb;
    if (b->cancel && *b->cancel) return 0;
    if (b->limit && b->len + n > b->limit) { b->overflow = 1; return 0; }
    if (b->len + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 4096;
        while (nc < b->len + n + 1) nc *= 2;
        char *nb = realloc(b->buf, nc);
        if (!nb) return 0;
        b->buf = nb; b->cap = nc;
    }
    memcpy(b->buf + b->len, ptr, n);
    b->len += n;
    b->buf[b->len] = 0;
    return n;
}

static int progress_cb(void *ud, curl_off_t a, curl_off_t b,
                       curl_off_t c, curl_off_t d) {
    (void)a;(void)b;(void)c;(void)d;
    const volatile int *f = ud;
    return (f && *f) ? 1 : 0;
}

static void set_err(search_provider_t *p, const char *code,
                    const char *msg, int retryable) {
    p->err_component = "search";
    p->err_code = code;
    p->err_message = msg;
    p->err_retryable = retryable;
}

static void map_http(search_provider_t *p, long s) {
    switch (s) {
    case 400: case 422:
        set_err(p, "provider_request_invalid", "provider rejected the request", 0); break;
    case 401:
        set_err(p, "authentication_failed", "provider rejected the API key", 0); break;
    case 403:
        set_err(p, "provider_forbidden", "provider denied access", 0); break;
    case 429:
        set_err(p, "rate_limited", "provider rate limit reached", 1); break;
    default:
        if (s >= 500) set_err(p, "provider_server_error", "provider server error", 1);
        else          set_err(p, "invalid_response", "unexpected HTTP status", 0);
    }
}

static void map_curl(search_provider_t *p, CURLcode rc) {
    switch (rc) {
    case CURLE_OPERATION_TIMEDOUT:
        set_err(p, "timeout", "request timed out", 1); break;
    case CURLE_COULDNT_RESOLVE_HOST:
    case CURLE_COULDNT_CONNECT:
        set_err(p, "network_failure", "could not reach provider", 1); break;
    case CURLE_SSL_CONNECT_ERROR:
    case CURLE_PEER_FAILED_VERIFICATION:
        set_err(p, "tls_failure", "TLS negotiation or verification failed", 0); break;
    case CURLE_ABORTED_BY_CALLBACK:
        set_err(p, "cancelled", "transfer aborted", 0); break;
    default:
        set_err(p, "network_failure", "network error", 1);
    }
}

static int simple_alnum(const char *s) {
    if (!s || !s[0]) return 0;
    for (const char *p = s; *p; p++) if (!isalnum((unsigned char)*p)) return 0;
    return 1;
}

static char *build_url(brave_cfg_t *cfg, const char *q, size_t count) {
    CURL *eh = curl_easy_init();
    if (!eh) return NULL;
    char *eq = curl_easy_escape(eh, q, 0);
    curl_easy_cleanup(eh);
    if (!eq) return NULL;

    size_t need = strlen(BRAVE_ENDPOINT) + strlen(eq) + 256;
    char *url = malloc(need);
    if (url) {
        snprintf(url, need,
            "%s?q=%s&count=%zu&offset=0&result_filter=web"
            "&text_decorations=false&spellcheck=false",
            BRAVE_ENDPOINT, eq, count);
        if (simple_alnum(cfg->country)) {
            size_t l = strlen(url);
            snprintf(url + l, need - l, "&country=%s", cfg->country);
        }
        if (simple_alnum(cfg->search_lang)) {
            size_t l = strlen(url);
            snprintf(url + l, need - l, "&search_lang=%s", cfg->search_lang);
        }
    }
    curl_free(eq);
    return url;
}

static int brave_execute(search_provider_t *p, const search_request_t *req,
                         search_sink_fn sink, void *ctx) {
    brave_cfg_t *cfg = p->ctx;
    p->err_component = NULL; p->err_code = NULL;
    p->err_message = NULL;   p->err_retryable = 0;
    p->last_response_bytes = 0;

    if (!cfg->api_key || !cfg->api_key[0]) {
        set_err(p, "provider_unavailable",
                "MSEARCH_BRAVE_API_KEY not set", 0);
        return -1;
    }
    if (!req->text || !req->text[0]) {
        set_err(p, "provider_request_invalid", "empty query", 0); return -1;
    }
    size_t qlen = strlen(req->text);
    if (qlen > BRAVE_MAX_Q_CHARS) {
        set_err(p, "provider_request_invalid", "query exceeds character limit", 0);
        return -1;
    }
    size_t words = 1;
    for (const char *s = req->text; *s; s++) if (*s == ' ') words++;
    if (words > BRAVE_MAX_Q_WORDS) {
        set_err(p, "provider_request_invalid", "query exceeds word limit", 0);
        return -1;
    }
    if (req->max_results == 0) {
        set_err(p, "provider_request_invalid", "max_results must be >= 1", 0);
        return -1;
    }

    size_t count = req->max_results;
    if (count > BRAVE_MAX_COUNT) count = BRAVE_MAX_COUNT;

    char *url = build_url(cfg, req->text, count);
    if (!url) { set_err(p, "internal_error", "url build failed", 0); return -1; }

    CURL *eh = curl_easy_init();
    if (!eh) { free(url); set_err(p, "internal_error", "curl init failed", 0); return -1; }

    resp_buf_t rb; memset(&rb, 0, sizeof rb);
    rb.limit  = req->max_response_bytes;
    rb.cancel = req->cancel;

    char auth[512];
    snprintf(auth, sizeof auth, "X-Subscription-Token: %s", cfg->api_key);
    struct curl_slist *hdrs = NULL;
    hdrs = curl_slist_append(hdrs, "Accept: application/json");
    hdrs = curl_slist_append(hdrs, auth);
    if (cfg->api_version && cfg->api_version[0]) {
        char av[64];
        snprintf(av, sizeof av, "X-Api-Version: %s", cfg->api_version);
        hdrs = curl_slist_append(hdrs, av);
    }

    long tmo = req->timeout_ms > 0 ? req->timeout_ms : BRAVE_DEFAULT_TIMEOUT_MS;
    long ctmo = tmo < 5000 ? tmo : 5000;

    curl_easy_setopt(eh, CURLOPT_URL, url);
    curl_easy_setopt(eh, CURLOPT_HTTPHEADER, hdrs);
    curl_easy_setopt(eh, CURLOPT_WRITEFUNCTION, write_cb);
    curl_easy_setopt(eh, CURLOPT_WRITEDATA, &rb);
    curl_easy_setopt(eh, CURLOPT_USERAGENT, "msearch/0.1");
    curl_easy_setopt(eh, CURLOPT_ACCEPT_ENCODING, "");
    curl_easy_setopt(eh, CURLOPT_FOLLOWLOCATION, 0L);
    curl_easy_setopt(eh, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(eh, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(eh, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(eh, CURLOPT_TIMEOUT_MS, tmo);
    curl_easy_setopt(eh, CURLOPT_CONNECTTIMEOUT_MS, ctmo);
    curl_easy_setopt(eh, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(eh, CURLOPT_XFERINFOFUNCTION, progress_cb);
    curl_easy_setopt(eh, CURLOPT_XFERINFODATA, (void *)req->cancel);

    CURLcode crc = curl_easy_perform(eh);
    long status = 0;
    curl_easy_getinfo(eh, CURLINFO_RESPONSE_CODE, &status);
    p->last_response_bytes = rb.len;

    int ret = 0;
    if (crc != CURLE_OK) {
        if (rb.overflow)
            set_err(p, "response_too_large", "response exceeded byte budget", 0);
        else if (req->cancel && *req->cancel)
            set_err(p, "cancelled", "cancelled by signal", 0);
        else
            map_curl(p, crc);
        ret = -1;
    } else if (status < 200 || status >= 300) {
        map_http(p, status);
        ret = -1;
    } else {
        size_t nres = 0;
        if (brave_parse_response(rb.buf ? rb.buf : "", rb.len,
                                 sink, ctx, &nres) != 0) {
            set_err(p, "invalid_response", "could not parse provider JSON", 0);
            ret = -1;
        } else {
            LOGI("brave: HTTP %ld, %zu bytes, %zu results\n",
                 status, rb.len, nres);
        }
    }

    curl_slist_free_all(hdrs);
    curl_easy_cleanup(eh);
    free(rb.buf);
    free(url);
    return ret;
}

static void brave_close(search_provider_t *p) {
    if (!p) return;
    brave_cfg_t *cfg = p->ctx;
    if (cfg) {
        free(cfg->api_key);
        free(cfg->country);
        free(cfg->search_lang);
        free(cfg->api_version);
        free(cfg);
    }
    free(p);
}

search_provider_t *search_provider_brave(void) {
    brave_cfg_t *cfg = calloc(1, sizeof *cfg);
    if (!cfg) return NULL;

    const char *k = getenv("MSEARCH_BRAVE_API_KEY");
    cfg->api_key = (k && k[0]) ? strdup(k) : NULL;
    const char *c = getenv("MSEARCH_BRAVE_COUNTRY");
    cfg->country = (c && c[0]) ? strdup(c) : NULL;
    const char *l = getenv("MSEARCH_BRAVE_SEARCH_LANG");
    cfg->search_lang = (l && l[0]) ? strdup(l) : NULL;
    const char *v = getenv("MSEARCH_BRAVE_API_VERSION");
    cfg->api_version = (v && v[0]) ? strdup(v) : NULL;

    search_provider_t *p = calloc(1, sizeof *p);
    if (!p) {
        free(cfg->api_key); free(cfg->country);
        free(cfg->search_lang); free(cfg->api_version);
        free(cfg);
        return NULL;
    }
    p->name = "brave";
    p->execute = brave_execute;
    p->close = brave_close;
    p->ctx = cfg;

    if (!cfg->api_key)
        LOGI("brave: MSEARCH_BRAVE_API_KEY not set; "
             "execute() will return provider_unavailable\n");
    return p;
}