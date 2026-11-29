#include "model.h"
#include <curl/curl.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static const char *model_url(void) {
    const char *u = getenv("MSEARCH_MODEL_URL");
    return (u && u[0]) ? u : NULL;
}

int model_available(void) { return model_url() ? 1 : 0; }

int model_task_policy(const char *task) {
    if (!model_url()) return 0;
    if (!task || !task[0]) return 0;
    return 1; /* model is subordinate; caller still enforces policy/evidence gates */
}

typedef struct { char *data; size_t len; size_t cap; size_t max; } mbuf_t;

static size_t mwrite(char *p, size_t s, size_t n, void *ud) {
    mbuf_t *b = ud; size_t total = s * n;
    if (b->len + total > b->max) total = b->max - b->len;
    if (b->len + total > b->cap) {
        size_t nc = b->cap ? b->cap * 2 : 4096;
        while (nc < b->len + total) nc *= 2;
        char *np = realloc(b->data, nc); if (!np) return 0;
        b->data = np; b->cap = nc;
    }
    memcpy(b->data + b->len, p, total); b->len += total;
    return total;
}

int model_complete(const char *task, char *out, size_t outsz) {
    const char *url = model_url();
    if (!url || !task) return -1;
    char body[8192];
    /* minimal JSON string escape of the task */
    size_t j = 0; body[j++] = '{'; body[j++] = '"'; body[j++]='p'; body[j++]='r'; body[j++]='o'; body[j++]='m'; body[j++]='p'; body[j++]='t'; body[j++]='"'; body[j++]=':'; body[j++]='"';
    for (const char *p = task; *p && j + 6 < sizeof body; p++) {
        if (*p == '"' || *p == '\\') body[j++] = '\\';
        if (*p == '\n') { body[j++]='\\'; body[j++]='n'; continue; }
        body[j++] = *p;
    }
    body[j++]='"'; body[j++]='}'; body[j] = 0;

    mbuf_t b = {0}; b.max = outsz > 0 ? outsz - 1 : 4096;
    CURL *c = curl_easy_init();
    if (!c) return -1;
    struct curl_slist *h = NULL;
    h = curl_slist_append(h, "Content-Type: application/json");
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
    if (b.data) { memcpy(out, b.data, b.len); out[b.len] = 0; free(b.data); }
    else out[0] = 0;
    return 0;
}