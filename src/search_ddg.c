#define _GNU_SOURCE
#include "search_provider.h"
#include "ms_log.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

typedef struct { char *data; size_t len; size_t cap; size_t max; int overflow; } dbuf_t;

static size_t dwrite(char *p, size_t s, size_t n, void *ud) {
    dbuf_t *b = ud; size_t total = s * n;
    if (b->len + total > b->max) { total = (b->max > b->len) ? b->max - b->len : 0; b->overflow = 1; }
    if (total == 0) return 0;
    if (b->len + total > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 8192;
        while (nc < b->len + total) nc *= 2;
        char *np = realloc(b->data, nc); if (!np) return 0;
        b->data = np; b->cap = nc;
    }
    memcpy(b->data + b->len, p, total); b->len += total;
    return total;
}

static char *url_decode(const char *s) {
    char *out = malloc(strlen(s) + 1);
    if (!out) return NULL;
    size_t j = 0;
    for (size_t i = 0; s[i]; i++) {
        if (s[i] == '%' && isxdigit((unsigned char)s[i+1]) && isxdigit((unsigned char)s[i+2])) {
            char hex[3] = { s[i+1], s[i+2], 0 };
            out[j++] = (char)strtol(hex, NULL, 16); i += 2;
        } else if (s[i] == '+') out[j++] = ' ';
        else out[j++] = s[i];
    }
    out[j] = 0;
    return out;
}

/* Extract the uddg= redirect target from a DDG href, else the href itself. */
static char *real_url(const char *href) {
    const char *u = strstr(href, "uddg=");
    if (u) { u += 5; const char *amp = strchr(u, '&'); size_t l = amp ? (size_t)(amp - u) : strlen(u); char *enc = malloc(l + 1); memcpy(enc, u, l); enc[l] = 0; char *dec = url_decode(enc); free(enc); return dec; }
    return strdup(href);
}

static void set_err(search_provider_t *p, const char *code, const char *msg) {
    p->err_component = "search"; p->err_code = code; p->err_message = msg; p->err_retryable = 1;
}

static int ddg_execute(search_provider_t *p, const search_request_t *req, search_sink_fn sink, void *ctx) {
    p->err_component = NULL; p->err_code = NULL; p->err_message = NULL; p->err_retryable = 0;
    p->last_response_bytes = 0;
    if (req->cancel && *req->cancel) { set_err(p, "cancelled", "cancelled"); return -1; }

    char url[2048];
    snprintf(url, sizeof url, "https://html.duckduckgo.com/html/?q=%s", req->text ? req->text : "");
    /* minimal: replace spaces with + (curl won't encode) */
    for (char *q = url; *q; q++) if (*q == ' ') *q = '+';

    dbuf_t b = {0}; b.max = req->max_response_bytes > 0 ? req->max_response_bytes : 2u*1024u*1024u;
    CURL *c = curl_easy_init();
    if (!c) { set_err(p, "internal_error", "curl init failed"); return -1; }
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, dwrite);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "msearch/0.1");
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, req->timeout_ms > 0 ? req->timeout_ms : 15000L);
    CURLcode rc = curl_easy_perform(c);
    curl_easy_cleanup(c);
    p->last_response_bytes = b.len;
    if (rc != CURLE_OK) { free(b.data); set_err(p, "provider_failed", curl_easy_strerror(rc)); return -1; }
    if (req->cancel && *req->cancel) { free(b.data); set_err(p, "cancelled", "cancelled"); return -1; }

    /* Parse result__a anchors + result__snippet. */
    char *html = b.data ? b.data : strdup("");
    int rank = 0;
    char *ptr = html;
    while ((ptr = strstr(ptr, "result__a")) != NULL && rank < (int)req->max_results) {
        char *href = strstr(ptr, "href=\"");
        if (!href) { ptr += 10; continue; }
        href += 6;
        char *endq = strchr(href, '"');
        if (!endq) break;
        size_t hl = (size_t)(endq - href);
        char *h = malloc(hl + 1); memcpy(h, href, hl); h[hl] = 0;
        char *u = real_url(h); free(h);
        /* title: text after the anchor's '>' up to '</a>' */
        char *gt = strchr(endq, '>');
        char *title = NULL;
        if (gt) { gt++; char *te = strstr(gt, "</a>"); if (te) { size_t tl = (size_t)(te - gt); title = malloc(tl + 1); memcpy(title, gt, tl); title[tl] = 0; } }
        /* snippet: nearest following result__snippet */
        char *snip = strstr(endq, "result__snippet");
        char *snippet = NULL;
        if (snip) { char *sg = strchr(snip, '>'); if (sg) { sg++; char *se = strstr(sg, "</a>"); if (se) { size_t sl = (size_t)(se - sg); snippet = malloc(sl + 1); memcpy(snippet, sg, sl); snippet[sl] = 0; } } }
        search_result_t r = { u, title, snippet, ++rank, 0 };
        if (sink(ctx, &r) != 0) { free(u); free(title); free(snippet); free(html); return -1; }
        free(u); free(title); free(snippet);
        ptr = endq;
    }
    free(html);
    return 0;
}

static void ddg_close(search_provider_t *p) { free(p); }

search_provider_t *search_provider_ddg(void) {
    search_provider_t *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->name = "ddg";
    p->execute = ddg_execute;
    p->close = ddg_close;
    return p;
}