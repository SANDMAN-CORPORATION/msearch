#include "cli.h"
#include "agent.h"
#include "protocol.h"
#include "intensity.h"
#include "ms_compat.h"
#include "ms_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { EMIT_HUMAN, EMIT_JSON } emit_mode_t;
typedef struct { const char *request_id; unsigned long seq; emit_mode_t mode; } emit_ctx_t;

static int use_color(void) {
    const char *t = getenv("TERM");
    return isatty(1) && t && strcmp(t, "dumb") != 0;
}

/* Extract a string value for key from a flat JSON object (best-effort). */
static void json_str(const char *js, const char *key, char *out, size_t outsz) {
    out[0] = 0;
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(js, pat);
    if (!p) return;
    p = strchr(p + strlen(pat), ':');
    if (!p) return;
    p++;
    while (*p == ' ' || *p == ':') p++;
    if (*p != '"') return;
    p++;
    size_t j = 0;
    for (; *p && j + 1 < outsz; p++) {
        if (*p == '\\' && p[1]) { p++; out[j++] = *p; continue; }
        if (*p == '"') break;
        out[j++] = *p;
    }
    out[j] = 0;
}

static long json_num(const char *js, const char *key) {
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(js, pat);
    if (!p) return 0;
    p = strchr(p + strlen(pat), ':');
    if (!p) return 0;
    p++;
    while (*p == ' ' || *p == ':') p++;
    return strtol(p, NULL, 10);
}

static double json_dbl(const char *js, const char *key) {
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\"", key);
    const char *p = strstr(js, pat);
    if (!p) return 0.0;
    p = strchr(p + strlen(pat), ':');
    if (!p) return 0.0;
    p++;
    while (*p == ' ' || *p == ':') p++;
    return strtod(p, NULL);
}

static void render_event(const agent_event_t *ev, const char *payload) {
    int c = use_color();
    const char *C = c ? "\033[36m" : "", *G = c ? "\033[32m" : "",
               *Y = c ? "\033[33m" : "", *R = c ? "\033[0m" : "", *D = c ? "\033[2m" : "";
    const char *t = ev->type;
    char val[512], num[64];
    if (strcmp(t, "query_planned") == 0) {
        json_str(payload, "perspective", val, sizeof val);
        json_str(payload, "query", num, sizeof num);
        printf("%s🔍 %s%s: %s\n", C, val, R, num);
    } else if (strcmp(t, "source_ranked") == 0) {
        char host[256]; json_str(payload, "host", host, sizeof host);
        double rel = json_dbl(payload, "relevance");
        printf("%s  source: %s%s (relevance %.2f)\n", C, host, R, rel);
    } else if (strcmp(t, "result_ranked") == 0) {
        json_str(payload, "title", val, sizeof val);
        char url[1024]; json_str(payload, "url", url, sizeof url);
        double score = json_num(payload, "rank_score");
        const char *h = strstr(url, "://");
        char host[256] = "";
        if (h) { h += 3; const char *slash = strchr(h, '/'); size_t hl = slash ? (size_t)(slash - h) : strlen(h); if (hl >= sizeof host) hl = sizeof host - 1; memcpy(host, h, hl); host[hl] = 0; }
        printf("  %s. %s%s%s\n", G, val[0] ? val : url, R, score ? "" : "");
        printf("     %s%s%s%s%s\n", D, url, R, host[0] ? "  " : "", host);
    } else if (strcmp(t, "completed") == 0) {
        long n = json_num(payload, "results");
        long s = json_num(payload, "sources");
        char st[64]; json_str(payload, "status", st, sizeof st);
        printf("\n%sDone:%s %ld results from %ld sources (%s)\n\n", G, R, n, s, st);
        if (n == 0)
            printf("%sLocal Datasets empty. Seed the corpus first:%s\n"
                   "  msearch crawl <url>      # autonomous same-host crawl\n"
                   "  msearch add <url>        # single page\n"
                   "Optional web discovery: msearch guide  (SearXNG / Brave)\n\n", Y, R);
    } else if (strcmp(t, "error") == 0) {
        char m[512]; json_str(payload, "message", m, sizeof m);
        printf("%sError: %s%s\n", Y, m[0] ? m : "search failed", R);
        printf("%sHint:%s configure discovery with 'msearch guide', or seed with 'msearch crawl <url>'.\n\n", Y, R);
    }
    /* started / search_started / search_completed are intentionally quiet in human mode */
}

static int cli_emit(void *ctx, const agent_event_t *ev) {
    emit_ctx_t *c = ctx;
    if (c->mode == EMIT_JSON) {
        protocol_emit_event(c->request_id, ++c->seq, ev->type, ev->payload_json);
    } else {
        render_event(ev, ev->payload_json);
    }
    return 0;
}

static void json_escape(const char *in, char *out, size_t outsz) {
    size_t j = 0;
    for (const char *p = in; *p && j + 6 < outsz; p++) {
        unsigned char c = (unsigned char)*p;
        if      (c == '"' || c == '\\') { out[j++]='\\'; out[j++]=(char)c; }
        else if (c == '\n') { out[j++]='\\'; out[j++]='n'; }
        else if (c == '\r') { out[j++]='\\'; out[j++]='r'; }
        else if (c == '\t') { out[j++]='\\'; out[j++]='t'; }
        else if (c < 0x20)  { j += (size_t)snprintf(out+j, outsz-j, "\\u%04x", c); }
        else out[j++] = (char)c;
    }
    out[j] = 0;
}

static int run_text(agent_t *a, const char *text, volatile int *cancel,
                    const char *rid, emit_mode_t mode) {
    LOGI("cli: request_id=%s text='%s'\n", rid, text);

    char esc[4096];
    json_escape(text, esc, sizeof esc);

    int ilevel = intensity_parse(getenv("MSEARCH_INTENSITY"));
    intensity_preset_t ip = intensity_preset(ilevel);

    char reqjson[6144];
    snprintf(reqjson, sizeof reqjson,
        "{\"protocol\":\"msearch/0.1\",\"type\":\"request\","
        "\"request_id\":\"%s\",\"mode\":\"rank\","
        "\"input\":{\"text\":\"%s\"},"
        "\"search\":{\"use_memory\":true},"
        "\"budget\":{\"queries\":%d,\"results_per_query\":%d,"
        "\"seconds\":30,\"bytes\":4000000},"
        "\"model\":{\"enabled\":false}}",
        rid, esc, ip.max_queries, ip.max_results);

    protocol_request_t pr;
    memset(&pr, 0, sizeof pr);
    if (protocol_decode_request(reqjson, strlen(reqjson), &pr) != 0) {
        emit_ctx_t ec = { rid, 1, mode };
        agent_event_t ev = { "error", "{\"status\":\"internal_error\"}" };
        cli_emit(&ec, &ev);
        return -1;
    }

    int m = protocol_mode_from_str(pr.mode);
    agent_request_t ar; memset(&ar, 0, sizeof ar);
    ar.request_id = pr.request_id;
    ar.mode = (m < 0) ? MS_MODE_RANK : (ms_mode_t)m;
    ar.input_text.ptr = pr.text;
    ar.input_text.len = strlen(pr.text);
    ar.max_queries = pr.max_queries;
    ar.max_results_per_query = pr.max_results_per_query;
    ar.max_seconds = pr.max_seconds;
    ar.max_bytes = pr.max_bytes;
    ar.source_count = ip.sources;
    ar.intensity = ilevel;
    ar.use_memory = pr.use_memory;
    ar.model_enabled = pr.model_enabled;
    ar.include_hosts = (const char * const *)pr.include_hosts;
    ar.include_hosts_count = pr.include_hosts_count;
    ar.exclude_hosts = (const char * const *)pr.exclude_hosts;
    ar.exclude_hosts_count = pr.exclude_hosts_count;

    emit_ctx_t ec = { pr.request_id, 0, mode };
    int rc = agent_run(a, &ar, cli_emit, &ec);

    protocol_free_request(&pr);
    (void)cancel;
    return rc;
}

int cli_run_one_ex(ms_db_t *db, search_provider_t *provider, const char *text,
                   volatile int *cancel, int json) {
    agent_t *a = agent_create(db, provider);
    if (!a) return -1;
    agent_set_cancel_flag(a, cancel);
    int rc = run_text(a, text, cancel, "000001", json ? EMIT_JSON : EMIT_HUMAN);
    agent_destroy(a);
    return rc;
}

int cli_run_loop_ex(ms_db_t *db, search_provider_t *provider, volatile int *cancel, int json) {
    agent_t *a = agent_create(db, provider);
    if (!a) return -1;
    agent_set_cancel_flag(a, cancel);

    unsigned long counter = 0;
    char line[4096];
    for (;;) {
        fputs("> ", stderr); fflush(stderr);
        if (!fgets(line, sizeof line, stdin)) break;
        size_t n = strlen(line);
        while (n && (line[n-1] == '\n' || line[n-1] == '\r')) line[--n] = 0;
        if (n == 0) break;

        char rid[16];
        snprintf(rid, sizeof rid, "%06lu", ++counter);
        run_text(a, line, cancel, rid, json ? EMIT_JSON : EMIT_HUMAN);
        if (cancel && *cancel) break;
    }
    agent_destroy(a);
    return 0;
}