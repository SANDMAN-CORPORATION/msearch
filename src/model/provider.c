#include "model.h"
#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static const char *model_url(void) {
    const char *u = getenv("MSEARCH_MODEL_URL");
    return (u && u[0]) ? u : NULL;
}
static const char *model_key(void) {
    const char *k = getenv("MSEARCH_MODEL_KEY");
    return k ? k : "";
}
static const char *model_name(void) {
    const char *m = getenv("MSEARCH_MODEL");
    return (m && m[0]) ? m : "local";
}

int model_available(void) { return model_url() ? 1 : 0; }

int model_task_policy(const char *task) {
    if (!model_url()) return 0;
    if (!task || !task[0]) return 0;
    return 1; /* subordinate; caller still enforces policy/evidence gates */
}

typedef struct { char *data; size_t len; size_t cap; size_t max; } mbuf_t;

static size_t mwrite(char *p, size_t s, size_t n, void *ud) {
    mbuf_t *b = ud; size_t total = s * n;
    if (b->len + total > b->max) total = (b->max > b->len) ? b->max - b->len : 0;
    if (total == 0) return 0;
    if (b->len + total > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 4096;
        while (nc < b->len + total) nc *= 2;
        char *np = realloc(b->data, nc); if (!np) return 0;
        b->data = np; b->cap = nc;
    }
    memcpy(b->data + b->len, p, total); b->len += total;
    return total;
}

/* Build an OpenAI Chat Completions request body with an escaped user message. */
static void build_body(char *out, size_t outsz, const char *task) {
    size_t j = 0;
    j += (size_t)snprintf(out + j, outsz - j,
        "{\"model\":\"%s\",\"messages\":[{\"role\":\"user\",\"content\":\"",
        model_name());
    for (const char *p = task; *p && j + 6 < outsz; p++) {
        if (*p == '"' || *p == '\\') out[j++] = '\\';
        if (*p == '\n') { out[j++]='\\'; out[j++]='n'; continue; }
        out[j++] = *p;
    }
    snprintf(out + j, outsz - j, "\"}]}");
}

/* Extract choices[0].message.content from a Chat Completions response (best-effort). */
static void extract_content(const char *resp, char *out, size_t outsz) {
    out[0] = 0;
    const char *m = strstr(resp, "\"content\"");
    if (!m) { snprintf(out, outsz, "%s", resp); return; }
    m += 9;
    while (*m == ' ' || *m == ':') m++;
    if (*m != '"') { snprintf(out, outsz, "%s", resp); return; }
    m++;
    size_t j = 0;
    for (; *m && j + 1 < outsz; m++) {
        if (*m == '\\' && m[1]) { m++; out[j++] = *m; continue; }
        if (*m == '"') break;
        out[j++] = *m;
    }
    out[j] = 0;
}

int model_complete(const char *task, char *out, size_t outsz) {
    const char *url = model_url();
    if (!url || !task) return -1;
    char body[8192];
    build_body(body, sizeof body, task);

    mbuf_t b = {0}; b.max = outsz > 0 ? outsz - 1 : 8192;
    CURL *c = curl_easy_init();
    if (!c) return -1;
    struct curl_slist *h = NULL;
    h = curl_slist_append(h, "Content-Type: application/json");
    if (model_key()[0]) {
        char auth[512];
        snprintf(auth, sizeof auth, "Authorization: Bearer %s", model_key());
        h = curl_slist_append(h, auth);
    }
    curl_easy_setopt(c, CURLOPT_URL, url);
    curl_easy_setopt(c, CURLOPT_POST, 1L);
    curl_easy_setopt(c, CURLOPT_POSTFIELDS, body);
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, h);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, mwrite);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &b);
    curl_easy_setopt(c, CURLOPT_TIMEOUT_MS, 30000L);
    CURLcode rc = curl_easy_perform(c);
    curl_slist_free_all(h);
    curl_easy_cleanup(c);
    if (rc != CURLE_OK) { free(b.data); return -1; }
    if (b.data) { extract_content(b.data, out, outsz); free(b.data); }
    else out[0] = 0;
    return 0;
}