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
typedef struct {
    const char *request_id;
    unsigned long seq;
    emit_mode_t mode;
    char hosts[24][64];
    int  nhosts;
} emit_ctx_t;

static int g_plain = 0, g_no_color = 0, g_border = 0;
static int g_result_no = 0;

void cli_set_output(int plain, int no_color, int border) {
    g_plain = plain; g_no_color = no_color; g_border = border;
}
int cli_plain(void)  { return g_plain; }
int cli_border(void) { return g_border; }

static int use_color(void) {
    if (g_no_color || g_plain) return 0;
    const char *nc = getenv("NO_COLOR");
    if (nc && nc[0]) return 0;
    const char *t = getenv("TERM");
    if (t && strcmp(t, "dumb") == 0) return 0;
    return isatty(1);
}
int cli_color_enabled(void) { return use_color(); }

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

static void trunc_to(char *d, size_t cap, const char *s, size_t max) {
    size_t n = s ? strlen(s) : 0;
    if (n <= max) { snprintf(d, cap, "%s", s ? s : ""); return; }
    if (max >= 1) { memcpy(d, s, max - 1); d[max - 1] = 0; }
    else d[0] = 0;
}

static void r_query(FILE *f, const char *p, int color, int plain) {
    char v[512], q[512];
    json_str(p, "perspective", v, sizeof v);
    json_str(p, "query", q, sizeof q);
    if (plain) { fprintf(f, "query\t%s\t%s\n", v, q); return; }
    const char *C = color ? "\033[36m" : "", *D = color ? "\033[2m" : "", *R = color ? "\033[0m" : "";
    fprintf(f, "%s\xe2\x96\xb8%s %s%s%s: %s\n", C, R, D, v, R, q); /* ▸ */
    g_result_no = 0;
}

static void r_source(FILE *f, const char *p, int color, int plain) {
    char host[256]; json_str(p, "host", host, sizeof host);
    double rel = json_dbl(p, "relevance");
    if (plain) { fprintf(f, "source\t%s\t%.2f\n", host, rel); return; }
    const char *C = color ? "\033[36m" : "", *D = color ? "\033[2m" : "", *R = color ? "\033[0m" : "";
    fprintf(f, "  %s\xe2\x96\xb8%s source %s%s%s  relevance %.2f\n", C, R, D, host, R, rel);
}

static void r_result(FILE *f, const char *p, int color, int plain, int width) {
    char title[512], url[1024];
    json_str(p, "title", title, sizeof title);
    json_str(p, "url", url, sizeof url);
    long score = json_num(p, "rank_score");
    const char *h = strstr(url, "://");
    char host[256] = "";
    if (h) { h += 3; const char *slash = strchr(h, '/'); size_t hl = slash ? (size_t)(slash - h) : strlen(h); if (hl >= sizeof host) hl = sizeof host - 1; memcpy(host, h, hl); host[hl] = 0; }
    if (plain) { fprintf(f, "%s\t%s\t%ld\t%s\n", url, title[0] ? title : url, score, host); return; }
    const char *G = color ? "\033[32m" : "", *D = color ? "\033[2m" : "", *R = color ? "\033[0m" : "";
    char tbuf[512];
    trunc_to(tbuf, sizeof tbuf, title[0] ? title : url, (size_t)(width > 8 ? width - 8 : 40));
    fprintf(f, "  %s%2d.%s %s\n", G, ++g_result_no, R, tbuf);
    fprintf(f, "      %s%s%s%s%s%s\n", D, url, R, host[0] ? "  \xc2\xb7  " : "", D, host);
    if (host[0]) fprintf(f, "%s", R);
}

static void r_completed(FILE *f, const char *p, int color, int plain) {
    long n = json_num(p, "results"), s = json_num(p, "sources");
    char st[64]; json_str(p, "status", st, sizeof st);
    if (plain) { fprintf(f, "completed\t%ld\t%ld\t%s\n", n, s, st); return; }
    const char *G = color ? "\033[32m" : "", *Y = color ? "\033[33m" : "", *R = color ? "\033[0m" : "";
    fprintf(f, "\n%s\xe2\x9c\x93 Done:%s %ld results \xc2\xb7 %ld sources \xc2\xb7 %s\n\n", G, R, n, s, st);
    if (n == 0)
        fprintf(f, "%sLocal Datasets empty. Seed the corpus first:%s\n"
                   "  msearch crawl <url>      # autonomous same-host crawl\n"
                   "  msearch add <url>        # single page\n"
                   "Optional web discovery: msearch guide  (SearXNG / Brave)\n\n", Y, R);
}

static void r_error(FILE *f, const char *p, int color, int plain) {
    char m[512]; json_str(p, "message", m, sizeof m);
    if (plain) { fprintf(f, "error\t%s\n", m[0] ? m : "search failed"); return; }
    const char *Y = color ? "\033[33m" : "", *R = color ? "\033[0m" : "";
    fprintf(f, "%sError: %s%s\n", Y, m[0] ? m : "search failed", R);
    fprintf(f, "%sHint:%s configure discovery with 'msearch guide', or seed with 'msearch crawl <url>'.\n\n", Y, R);
}

static void render_event_ex(FILE *f, const agent_event_t *ev, const char *payload,
                            int color, int plain, int width) {
    const char *t = ev->type;
    if (strcmp(t, "query_planned") == 0) r_query(f, payload, color, plain);
    else if (strcmp(t, "source_ranked") == 0) r_source(f, payload, color, plain);
    else if (strcmp(t, "result_ranked") == 0) r_result(f, payload, color, plain, width);
    else if (strcmp(t, "completed") == 0) r_completed(f, payload, color, plain);
    else if (strcmp(t, "error") == 0) r_error(f, payload, color, plain);
    /* started / search_started / search_completed are intentionally quiet in human mode */
}

static void render_event(const agent_event_t *ev, const char *payload) {
    render_event_ex(stdout, ev, payload, use_color(), g_plain, 80);
}

static void ctx_add_host(emit_ctx_t *c, const char *url) {
    const char *h = strstr(url, "://");
    char host[64] = "";
    if (h) { h += 3; const char *slash = strchr(h, '/'); size_t hl = slash ? (size_t)(slash - h) : strlen(h); if (hl >= sizeof host) hl = sizeof host - 1; memcpy(host, h, hl); host[hl] = 0; }
    if (!host[0] || c->nhosts >= 24) return;
    for (int i = 0; i < c->nhosts; i++) if (strcmp(c->hosts[i], host) == 0) return;
    snprintf(c->hosts[c->nhosts++], 64, "%s", host);
}

static int cli_emit(void *ctx, const agent_event_t *ev) {
    emit_ctx_t *c = ctx;
    if (c->mode == EMIT_JSON) {
        protocol_emit_event(c->request_id, ++c->seq, ev->type, ev->payload_json);
    } else {
        if (strcmp(ev->type, "result_ranked") == 0) {
            char url[1024]; json_str(ev->payload_json, "url", url, sizeof url);
            ctx_add_host(c, url);
        }
        render_event(ev, ev->payload_json);
        if (strcmp(ev->type, "completed") == 0 && c->nhosts > 0 && !g_plain) {
            int color = use_color();
            const char *D = color ? "\033[2m" : "", *R = color ? "\033[0m" : "";
            fprintf(stdout, "%shosts:%s", D, R);
            for (int i = 0; i < c->nhosts; i++) fprintf(stdout, " %s", c->hosts[i]);
            fprintf(stdout, "\n\n");
        }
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

/* Parse a leading bang (!gh, !yt, !so, !w, !mdn; !! = force external).
   Writes the remaining query to out and the mapped host (if any) to host. */
static void bang_apply(const char *in, char *out, size_t ocap, char *host, size_t hcap) {
    out[0] = 0; host[0] = 0;
    const char *p = in;
    while (*p == ' ') p++;
    if (*p == '!') {
        const char *q = p + 1;
        if (*q != '!') {
            char code[8]; int n = 0;
            while (q[n] && q[n] != ' ' && n < 7) { code[n] = q[n]; n++; }
            code[n] = 0;
            const char *h = "";
            if (!strcmp(code, "gh")) h = "github.com";
            else if (!strcmp(code, "yt")) h = "youtube.com";
            else if (!strcmp(code, "so")) h = "stackoverflow.com";
            else if (!strcmp(code, "w")) h = "wikipedia.org";
            else if (!strcmp(code, "mdn")) h = "developer.mozilla.org";
            if (h[0]) { snprintf(host, hcap, "%s", h); q += n; while (*q == ' ') q++; }
        } else {
            q++; /* !! consumes both, force external (no host filter) */
        }
        p = q;
    }
    snprintf(out, ocap, "%s", p);
}

static int run_text(agent_t *a, const char *text, volatile int *cancel,
                    const char *rid, emit_mode_t mode) {
    LOGI("cli: request_id=%s text='%s'\n", rid, text);

    char clean[4096], host[256];
    bang_apply(text, clean, sizeof clean, host, sizeof host);

    char esc[4096];
    json_escape(clean, esc, sizeof esc);

    int ilevel = intensity_parse(getenv("MSEARCH_INTENSITY"));
    intensity_preset_t ip = intensity_preset(ilevel);

    char inc[160] = "";
    if (host[0]) snprintf(inc, sizeof inc, ",\"include_hosts\":[\"%s\"]", host);

    char reqjson[6144];
    snprintf(reqjson, sizeof reqjson,
        "{\"protocol\":\"msearch/0.1\",\"type\":\"request\","
        "\"request_id\":\"%s\",\"mode\":\"rank\","
        "\"input\":{\"text\":\"%s\"},"
        "\"search\":{\"use_memory\":true%s},"
        "\"budget\":{\"queries\":%d,\"results_per_query\":%d,"
        "\"seconds\":30,\"bytes\":4000000},"
        "\"model\":{\"enabled\":false}}",
        rid, esc, inc, ip.max_queries, ip.max_results);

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