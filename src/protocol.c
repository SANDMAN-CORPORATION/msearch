#include "protocol.h"
#include "ms_log.h"
#include "jsmn.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static char *tok_dup(const char *js, const jsmntok_t *t) {
    int n = t->end - t->start;
    char *s = malloc((size_t)n + 1);
    if (!s) return NULL;
    memcpy(s, js + t->start, (size_t)n);
    s[n] = 0;
    return s;
}
static long tok_long(const char *js, const jsmntok_t *t) {
    char b[32]; int n = t->end - t->start;
    if (n > 31) n = 31;
    memcpy(b, js + t->start, (size_t)n); b[n] = 0;
    return strtol(b, NULL, 10);
}
static int tok_bool(const char *js, const jsmntok_t *t) {
    int n = t->end - t->start;
    return n == 4 && memcmp(js + t->start, "true", 4) == 0;
}
static int tok_eq(const char *js, const jsmntok_t *t, const char *s) {
    int n = t->end - t->start;
    return (int)strlen(s) == n && memcmp(js + t->start, s, (size_t)n) == 0;
}
static void tok_repr(const char *js, const jsmntok_t *t, char *out, size_t osz) {
    int n = t->end - t->start;
    if (n < 0) n = 0;
    if ((size_t)n >= osz) n = (int)osz - 1;
    memcpy(out, js + t->start, (size_t)n);
    out[n] = 0;
}

/* Return the index one past the last token belonging to T[i].
   ARRAY  : size = element count   (1 token each).
   OBJECT : size = pair count      (2 tokens per pair: key + value). */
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
        for (int j = 0; j < T[i].size; j++) {
            k++;                     /* key   */
            k = skip_value(T, n, k); /* value */
        }
        return k;
    }
    return i + 1;
}

static int find_key(const char *js, const jsmntok_t *T, int n,
                    int obj, const char *key) {
    if (obj < 0 || obj >= n || T[obj].type != JSMN_OBJECT) {
        LOGT("find_key(%s): obj=%d is not an object\n", key, obj);
        return -1;
    }
    int i = obj + 1;
    for (int p = 0; p < T[obj].size && i + 1 < n; p++) {
        if (T[i].type != JSMN_STRING) {
            LOGT("find_key(%s): slot %d not a string key (type=%d)\n",
                 key, i, T[i].type);
            return -1;
        }
        if (ms_debug >= 2) {
            char kb[64]; tok_repr(js, &T[i], kb, sizeof kb);
            LOGT("find_key(%s): candidate key='%s' at %d\n", key, kb, i);
        }
        if (tok_eq(js, &T[i], key)) {
            int vidx = i + 1;
            LOGT("find_key(%s): matched, value idx=%d\n", key, vidx);
            return vidx;
        }
        i = skip_value(T, n, i + 1);
    }
    LOGT("find_key(%s): not found\n", key);
    return -1;
}

static int decode_string_array(const char *json, const jsmntok_t *T, int n,
                               int arr_idx, char ***out, size_t *out_count) {
    *out = NULL; *out_count = 0;
    if (arr_idx < 0 || arr_idx >= n) return 0;   /* absent -> empty */
    if (T[arr_idx].type != JSMN_ARRAY) return -1; /* present but not an array */
    int sz = T[arr_idx].size;
    if (sz <= 0) return 0;
    char **arr = calloc((size_t)sz, sizeof *arr);
    if (!arr) return -1;
    int i = arr_idx + 1;
    size_t k = 0;
    for (int j = 0; j < sz && i < n; j++) {
        if (T[i].type == JSMN_STRING) {
            char *s = tok_dup(json, &T[i]);
            if (s) {
                for (char *p = s; *p; p++)
                    if (*p >= 'A' && *p <= 'Z') *p += 32;
                arr[k++] = s;
            }
        }
        i = skip_value(T, n, i);
    }
    *out = arr; *out_count = k;
    return 0;
}

int protocol_decode_request(const char *json, size_t len, protocol_request_t *out) {
    memset(out, 0, sizeof *out);
    out->max_queries = 4;
    out->max_results_per_query = 10;

    jsmn_parser p; jsmn_init(&p);
    static jsmntok_t T[512];
    int n = jsmn_parse(&p, json, len, T, 512);
    LOGI("protocol_decode: jsmn_parse -> %d tokens (len=%zu)\n", n, len);
    if (n < 0) {
        LOGI("protocol_decode: jsmn error %d "
             "(-1=NOMEM, -2=INVAL, -3=PART/truncated)\n", n);
        return -1;
    }
    if (n == 0 || T[0].type != JSMN_OBJECT) {
        LOGI("protocol_decode: root is not an object (n=%d)\n", n);
        return -1;
    }

    if (ms_debug >= 2) {
        for (int i = 0; i < n; i++) {
            char b[80];
            if (T[i].type == JSMN_STRING || T[i].type == JSMN_PRIMITIVE)
                tok_repr(json, &T[i], b, sizeof b);
            else
                snprintf(b, sizeof b, "<%s size=%d>",
                         T[i].type == JSMN_OBJECT ? "obj" : "arr", T[i].size);
            LOGT("  tok[%d] type=%d start=%d end=%d size=%d  %s\n",
                 i, T[i].type, T[i].start, T[i].end, T[i].size, b);
        }
    }

    int i;
    i = find_key(json, T, n, 0, "protocol");
    if (i < 0) { LOGI("protocol_decode: missing 'protocol'\n"); return -1; }
    if (!tok_eq(json, &T[i], "msearch/0.1")) {
        char b[64]; tok_repr(json, &T[i], b, sizeof b);
        LOGI("protocol_decode: bad protocol value '%s' (expected msearch/0.1)\n", b);
        return -1;
    }
    i = find_key(json, T, n, 0, "type");
    if (i < 0) { LOGI("protocol_decode: missing 'type'\n"); return -1; }
    if (!tok_eq(json, &T[i], "request")) {
        char b[64]; tok_repr(json, &T[i], b, sizeof b);
        LOGI("protocol_decode: bad type '%s' (expected request)\n", b);
        return -1;
    }
    i = find_key(json, T, n, 0, "request_id");
    if (i < 0) { LOGI("protocol_decode: missing 'request_id'\n"); return -1; }
    out->request_id = tok_dup(json, &T[i]);

    i = find_key(json, T, n, 0, "mode");
    if (i < 0) { LOGI("protocol_decode: missing 'mode'\n"); goto fail; }
    out->mode = tok_dup(json, &T[i]);

    i = find_key(json, T, n, 0, "input");
    if (i < 0 || T[i].type != JSMN_OBJECT) {
        LOGI("protocol_decode: missing/invalid 'input'\n"); goto fail;
    }
    {
        int t = find_key(json, T, n, i, "text");
        if (t < 0) { LOGI("protocol_decode: missing input.text\n"); goto fail; }
        out->text = tok_dup(json, &T[t]);
        if (!out->text || !out->text[0]) {
            LOGI("protocol_decode: empty input.text\n"); goto fail;
        }
    }

    i = find_key(json, T, n, 0, "budget");
    if (i >= 0 && T[i].type == JSMN_OBJECT) {
        int q = find_key(json, T, n, i, "queries");
        if (q >= 0) out->max_queries = (size_t)tok_long(json, &T[q]);
        int rq = find_key(json, T, n, i, "results_per_query");
        if (rq >= 0) out->max_results_per_query = (size_t)tok_long(json, &T[rq]);
        int sec = find_key(json, T, n, i, "seconds");
        if (sec >= 0) out->max_seconds = (size_t)tok_long(json, &T[sec]);
        int byt = find_key(json, T, n, i, "bytes");
        if (byt >= 0) out->max_bytes = (size_t)tok_long(json, &T[byt]);
    }

    i = find_key(json, T, n, 0, "search");
    if (i >= 0 && T[i].type == JSMN_OBJECT) {
        int um = find_key(json, T, n, i, "use_memory");
        if (um >= 0) out->use_memory = tok_bool(json, &T[um]);
        int rc = find_key(json, T, n, i, "recrawl_memory");
        if (rc >= 0) out->recrawl_memory = tok_bool(json, &T[rc]);
      int hosts = find_key(json, T, n, i, "hosts");
    if (hosts >= 0 && T[hosts].type == JSMN_OBJECT) {
        int inc = find_key(json, T, n, hosts, "include");
        int exc = find_key(json, T, n, hosts, "exclude");
        if (inc >= 0) {
            if (decode_string_array(json, T, n, inc,
                    &out->include_hosts, &out->include_hosts_count) != 0)
                goto fail;
        }
        if (exc >= 0) {
            if (decode_string_array(json, T, n, exc,
                    &out->exclude_hosts, &out->exclude_hosts_count) != 0)
                goto fail;
        }
    }
    }
 
    i = find_key(json, T, n, 0, "model");
    if (i >= 0 && T[i].type == JSMN_OBJECT) {
        int me = find_key(json, T, n, i, "enabled");
        if (me >= 0) out->model_enabled = tok_bool(json, &T[me]);
    }

    LOGI("protocol_decode: ok request_id=%s mode=%s text='%s' "
         "q=%zu rpq=%zu sec=%zu bytes=%zu mem=%d model=%d\n",
         out->request_id, out->mode, out->text,
         out->max_queries, out->max_results_per_query,
         out->max_seconds, out->max_bytes,
         out->use_memory, out->model_enabled);
    return 0;

fail:
    protocol_free_request(out);
    return -1;
}

void protocol_free_request(protocol_request_t *r) {
    if (!r) return;
    free((void *)r->request_id);
    free((void *)r->mode);
    free((void *)r->text);
    if (r->include_hosts) {
        for (size_t k = 0; k < r->include_hosts_count; k++)
            free(r->include_hosts[k]);
        free(r->include_hosts);
    }
    if (r->exclude_hosts) {
        for (size_t k = 0; k < r->exclude_hosts_count; k++)
            free(r->exclude_hosts[k]);
        free(r->exclude_hosts);
    }
    memset(r, 0, sizeof *r);
}

int protocol_mode_from_str(const char *s) {
    if (!s) return -1;
    if (strcmp(s, "rank") == 0)        return 0;
    if (strcmp(s, "investigate") == 0) return 1;
    if (strcmp(s, "research") == 0)    return 2;
    return -1;
}

int protocol_emit_event(const char *rid, unsigned long seq,
                        const char *event, const char *payload) {
    if (!payload) payload = "{}";
    printf("{\"protocol\":\"msearch/0.1\",\"type\":\"event\","
           "\"request_id\":\"%s\",\"seq\":%lu,\"event\":\"%s\",\"data\":%s}\n",
           rid ? rid : "", seq, event, payload);
    fflush(stdout);
    return 0;
}