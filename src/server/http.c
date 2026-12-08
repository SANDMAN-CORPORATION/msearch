#define _GNU_SOURCE
#include "db.h"
#include "search_provider.h"
#include "agent.h"
#include "crawl.h"
#include "relevance.h"
#include "intensity.h"
#include "ms_compat.h"
#include "ms_log.h"
#include "json.h"
#include "jsmn.h"
#include "url.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <strings.h>
#include <string.h>
#include <ctype.h>
#include <signal.h>
#include <time.h>

static volatile sig_atomic_t g_stop = 0;
static void on_int(int s) { (void)s; g_stop = 1; }

typedef struct { int fd; } resp_ctx_t;

#define MAX_REQ    65536
#define MAX_HEADER 16384
#define MAX_BODY   65536

static int write_all(int fd, const void *buf, size_t n);

static int http_emit(void *ctx, const agent_event_t *ev) {
    resp_ctx_t *r = ctx;
    char line[8192];
    snprintf(line, sizeof line,
        "{\"protocol\":\"msearch/0.1\",\"type\":\"event\",\"event\":\"%s\",\"data\":%s}\n",
        ev->type, ev->payload_json ? ev->payload_json : "{}");
    if (write_all(r->fd, line, strlen(line)) != 0) return -1;
    return 0;
}

/* ---------- bounded request framing ---------- */

static const char *find_ci(const char *hay, const char *needle) {
    for (; *hay; hay++) {
        size_t i = 0;
        while (hay[i] && needle[i] &&
               tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (!needle[i]) return hay;
    }
    return NULL;
}

/* Reads one request into `req` (cap bytes). Fills method/path/query and points
   *body at the body within req. Returns 0 ok, -1 malformed, -2 too large. */
int read_request(int fd, char *req, size_t cap,
                 char *method, size_t mcap, char *path, size_t pcap,
                 char *query, size_t qcap, char **body, size_t *body_len) {
    size_t n = 0;
    while (n < cap - 1) {
        ssize_t r = read(fd, req + n, cap - 1 - n);
        if (r <= 0) break;
        n += (size_t)r;
        req[n] = 0;
        if (strstr(req, "\r\n\r\n")) break;
        if (n >= MAX_HEADER) return -2;
    }
    req[n] = 0;
    char *hdr_end = strstr(req, "\r\n\r\n");
    if (!hdr_end) return (n >= cap - 1) ? -2 : -1;
    size_t hdr_len = (size_t)(hdr_end - req);

    char *sp = strchr(req, ' ');
    if (!sp) return -1;
    size_t ml = (size_t)(sp - req);
    if (ml >= mcap) ml = mcap - 1;
    memcpy(method, req, ml); method[ml] = 0;

    char *path_start = sp + 1;
    char *pend = strchr(path_start, ' ');
    if (!pend) return -1;
    size_t pl = (size_t)(pend - path_start);
    if (pl >= pcap) pl = pcap - 1;
    memcpy(path, path_start, pl); path[pl] = 0;

    query[0] = 0;
    char *q = strchr(path, '?');
    if (q) {
        *q = 0;
        size_t ql = strlen(q + 1);
        if (ql >= qcap) ql = qcap - 1;
        memcpy(query, q + 1, ql); query[ql] = 0;
    }

    /* Reject unsupported transfer encodings (no chunked support). */
    const char *te = find_ci(req, "transfer-encoding:");
    if (te) {
        /* skip whitespace */
        const char *p = te + 18;
        while (*p == ' ' || *p == '\t') p++;
        if (strncasecmp(p, "identity", 8) != 0) return -1;
    }
    /* Reject duplicate/conflicting Content-Length. */
    long content_len = 0; int have_cl = 0;
    const char *search = req;
    int cl_count = 0;
    const char *cl;
    while ((cl = find_ci(search, "content-length:")) != NULL) {
        cl_count++;
        long v = strtol(cl + 15, NULL, 10);
        if (cl_count == 1) { content_len = v; have_cl = 1; }
        else if (v != content_len) return -1;
        search = cl + 15;
        if (search >= req + hdr_len) break;
    }
    if (!have_cl) content_len = 0;
    if (content_len < 0) content_len = 0;
    if (content_len > MAX_BODY) return -2;

    size_t body_start = hdr_len + 4;
    size_t have = (n > body_start) ? n - body_start : 0;
    while (have < (size_t)content_len && n < cap - 1) {
        ssize_t r = read(fd, req + n, cap - 1 - n);
        if (r <= 0) break;
        n += (size_t)r;
        have = (n > body_start) ? n - body_start : 0;
    }
    req[n] = 0;
    if (have < (size_t)content_len) return -1;
    *body = req + body_start;
    *body_len = (size_t)content_len;
    return 0;
}

/* ---------- JSON helpers (jsmn traversal) ---------- */

/* json_span and jget are provided by src/json.c. */

static long jget_long(const char *js, size_t len, const char *key, long dflt) {
    char b[64];
    if (!jget(js, len, key, b, sizeof b) || !b[0]) return dflt;
    return strtol(b, NULL, 10);
}

/* ---------- JSON string escaping ---------- */

static void json_escape(const char *src, char *out, size_t cap) {
    size_t o = 0;
    for (const char *p = src; *p && o + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') { if (o + 2 < cap) { out[o++] = '\\'; out[o++] = (char)c; } }
        else if (c == '\n') { out[o++] = '\\'; out[o++] = 'n'; }
        else if (c == '\r') { out[o++] = '\\'; out[o++] = 'r'; }
        else if (c == '\t') { out[o++] = '\\'; out[o++] = 't'; }
        else if (c == '\b') { out[o++] = '\\'; out[o++] = 'b'; }
        else if (c == '\f') { out[o++] = '\\'; out[o++] = 'f'; }
        else if (c < 0x20) { o += (size_t)snprintf(out + o, cap - o, "\\u%04x", c); }
        else out[o++] = (char)c;
    }
    out[o] = 0;
}

static int write_all(int fd, const void *buf, size_t n) {
    const char *p = buf;
    size_t left = n;
    while (left > 0) {
        ssize_t w = write(fd, p, left);
        if (w <= 0) return -1;
        p += w; left -= (size_t)w;
    }
    return 0;
}

static void send_json(int fd, int code, const char *status, const char *body) {
    char hdr[256];
    int hl = snprintf(hdr, sizeof hdr,
        "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: %zu\r\n\r\n",
        code, status, strlen(body));
    if (write_all(fd, hdr, (size_t)hl) != 0) return;
    if (write_all(fd, body, strlen(body)) != 0) return;
}

/* ---------- handlers ---------- */

static void handle_crawl_post(int fd, const char *mem_path, const char *body, size_t blen) {
    char url[1024] = {0}, scope[16] = "host", canon[1024] = {0};
    jget(body, blen, "url", url, sizeof url);
    if (!url[0]) { send_json(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing url\"}"); return; }
    if (url_canonicalize(url, canon, sizeof canon) != 0) { send_json(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid url\"}"); return; }
    long depth = jget_long(body, blen, "depth", 4);
    long max_pages = jget_long(body, blen, "max_pages", 500);
    jget(body, blen, "scope", scope, sizeof scope);
    if (strcmp(scope, "host") != 0 && strcmp(scope, "domain") != 0 && strcmp(scope, "external") != 0) {
        send_json(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"invalid scope\"}"); return;
    }
    /* Derive scope_value from the canonical URL. */
    char scope_value[256] = {0};
    const char *p = strstr(canon, "://");
    if (p) { p += 3; const char *q = p; while (*q && *q != '/' && *q != ':' && *q != '?') q++; size_t hl = (size_t)(q - p); if (hl >= sizeof scope_value) hl = sizeof scope_value - 1; memcpy(scope_value, p, hl); scope_value[hl] = 0; }
    char sv[256] = {0};
    if (strcmp(scope, "host") == 0) snprintf(sv, sizeof sv, "%s", scope_value);
    else if (strcmp(scope, "domain") == 0) url_registrable_domain(scope_value, sv, sizeof sv);
    /* external -> empty scope_value */

    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) { send_json(fd, 500, "Internal Server Error", "{\"ok\":false}"); return; }
    frontier_enqueue_scoped(db, canon, 0, 1000000.0, scope, sv);
    db_close(db);

#ifndef _WIN32
    pid_t pid = fork();
    if (pid == 0) {
        setsid();
        char envbuf[1200];
        snprintf(envbuf, sizeof envbuf, "MSEARCH_MEMORY=%s", mem_path);
        putenv(envbuf);
        char dbuf[32], pbuf[32];
        snprintf(dbuf, sizeof dbuf, "MSEARCH_CRAWL_DEPTH=%ld", depth);
        putenv(dbuf);
        snprintf(pbuf, sizeof pbuf, "MSEARCH_CRAWL_MAX_PAGES=%ld", max_pages);
        putenv(pbuf);
        crawl_cfg_t cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.max_depth = (int)depth;
        cfg.max_pages = (int)max_pages;
        cfg.scope = scope;
        crawl_drain(&cfg, NULL, NULL, NULL);
        _exit(0);
    }
#else
    /* Windows: synchronous drain with budget cap. */
    {
        crawl_cfg_t cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.max_depth = (int)depth;
        cfg.max_pages = (int)max_pages;
        cfg.scope = scope;
        crawl_drain(&cfg, NULL, NULL, NULL);
    }
#endif
    char eurl[2048], escope[64], resp[4300];
    json_escape(canon, eurl, sizeof eurl);
    json_escape(scope, escope, sizeof escope);
    int rl = snprintf(resp, sizeof resp,
        "{\"ok\":true,\"url\":\"%s\",\"depth\":%ld,\"max_pages\":%ld,\"scope\":\"%s\"}",
        eurl, depth, max_pages, escope);
    send_json(fd, 202, "Accepted", resp);
    (void)rl;
}

static long count(sqlite3 *h, const char *sql);

static void handle_crawl_status(int fd, const char *mem_path) {
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) { send_json(fd, 500, "Internal Server Error", "{\"ok\":false}"); return; }
    int p = frontier_count_state(db, 0), a = frontier_count_state(db, 1);
    int d = frontier_count_state(db, 2), f = frontier_count_state(db, 3);
    int s = frontier_count_state(db, 4);
    long workers = count(db_handle(db),
        "SELECT COUNT(DISTINCT owner) FROM frontier WHERE state=1 AND owner IS NOT NULL");
    char resp[512];
    snprintf(resp, sizeof resp,
        "{\"pending\":%d,\"active\":%d,\"done\":%d,\"failed\":%d,\"skipped\":%d,\"workers\":%ld}",
        p, a, d, f, s, workers);
    send_json(fd, 200, "OK", resp);
    db_close(db);
}

static long count(sqlite3 *h, const char *sql) {
    sqlite3_stmt *st = NULL;
    long c = 0;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) c = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    return c;
}

static void handle_scrape_post(int fd, const char *mem_path, const char *body, size_t blen) {
    char query[1024] = {0};
    jget(body, blen, "query", query, sizeof query);
    if (!query[0]) { send_json(fd, 400, "Bad Request", "{\"ok\":false,\"error\":\"missing query\"}"); return; }
    long intensity = jget_long(body, blen, "intensity", 2);
    if (intensity < 0) intensity = 0;
    if (intensity > 4) intensity = 4;
    intensity_preset_t ip = intensity_preset((int)intensity);
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) { send_json(fd, 500, "Internal Server Error", "{\"ok\":false}"); return; }
    int n = relevance_gate(db, query, ip.threshold, ip.sources * 4, NULL);
    db_close(db);
#ifndef _WIN32
    if (n > 0) {
        pid_t pid = fork();
        if (pid == 0) {
            setsid();
            char envbuf[1200];
            snprintf(envbuf, sizeof envbuf, "MSEARCH_MEMORY=%s", mem_path);
            putenv(envbuf);
            crawl_drain(NULL, NULL, NULL, NULL);
            _exit(0);
        }
    }
#endif
    char eq[2048], resp[4200];
    json_escape(query, eq, sizeof eq);
    snprintf(resp, sizeof resp, "{\"ok\":true,\"promoted\":%d,\"query\":\"%s\"}", n, eq);
    send_json(fd, 202, "Accepted", resp);
}

static void handle_registry_status(int fd, const char *mem_path) {
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) { send_json(fd, 500, "Internal Server Error", "{\"ok\":false}"); return; }
    sqlite3 *h = db_handle(db);
    long total = count(h, "SELECT COUNT(*) FROM source_registry");
    long scraped = count(h, "SELECT COUNT(*) FROM source_registry WHERE scraped=1");
    long pending = total - scraped;
    char resp[512];
    snprintf(resp, sizeof resp,
        "{\"total\":%ld,\"scraped\":%ld,\"pending\":%ld}", total, scraped, pending);
    send_json(fd, 200, "OK", resp);
    db_close(db);
}

/* ---- OpenAI-compatible adapter (integration layer) ---- */

static int json_last_user(const char *js, size_t len, char *out, size_t cap) {
    out[0] = 0;
    jsmn_parser pr;
    jsmn_init(&pr);
    int n = jsmn_parse(&pr, js, len, NULL, 0);
    if (n <= 0) return 0;
    jsmntok_t *t = calloc((size_t)n, sizeof *t);
    if (!t) return 0;
    jsmn_init(&pr);
    if (jsmn_parse(&pr, js, len, t, (unsigned int)n) <= 0) { free(t); return 0; }
    int i = 1, msgs = -1;
    int members = (t[0].type == JSMN_OBJECT) ? t[0].size : 0;
    for (int m = 0; m < members && i + 1 < n; m++) {
        jsmntok_t *k = &t[i], *v = &t[i + 1];
        int advance = 2;
        if (v->type == JSMN_OBJECT || v->type == JSMN_ARRAY) advance += v->size;
        if (k->type == JSMN_STRING && (size_t)(k->end - k->start) == 8 &&
            strncmp(js + k->start, "messages", 8) == 0) { msgs = i; }
        i += advance;
        if (msgs >= 0) break;
    }
    int found = 0;
    if (msgs >= 0 && msgs < n) {
        int ai = msgs + 1;
        int aend = msgs + json_span(t, n, msgs);
        while (ai < aend && ai < n) {
            int ospan = json_span(t, n, ai);
            int oi = ai + 1;
            int oend = ai + ospan;
            ai += ospan;
            const char *role = NULL; size_t rl = 0;
            const char *content = NULL; size_t cl = 0;
            int j = oi;
            while (j < oend && j < n) {
                jsmntok_t *k = &t[j], *v = &t[j + 1];
                int vspan = json_span(t, n, j + 1);
                if (k->type == JSMN_STRING) {
                    size_t kl = (size_t)(k->end - k->start);
                    if (kl == 4 && strncmp(js + k->start, "role", 4) == 0 && v->type == JSMN_STRING) {
                        role = js + v->start; rl = (size_t)(v->end - v->start);
                    } else if (kl == 7 && strncmp(js + k->start, "content", 7) == 0 && v->type == JSMN_STRING) {
                        content = js + v->start; cl = (size_t)(v->end - v->start);
                    }
                }
                j += 1 + vspan; /* key (1) + value span */
                if (j <= oi) break;
            }
            if (role && rl == 4 && strncmp(role, "user", 4) == 0 && content) {
                if (!json_decode_string(content, cl, out, cap)) {
                    size_t c2 = cl;
                    if (c2 >= cap) c2 = cap - 1;
                    memcpy(out, content, c2);
                    out[c2] = 0;
                }
                found = 1;
            }
        }
    }
    free(t);
    return found;
}

typedef struct {
    char completed[1024];
    char claim[512];
    char urls[8][1024];
    int n_urls;
} oai_ctx_t;

static int oai_collect(void *v, const agent_event_t *ev) {
    oai_ctx_t *c = v;
    if (strcmp(ev->type, "completed") == 0 || strcmp(ev->type, "cancelled") == 0) {
        snprintf(c->completed, sizeof c->completed, "%s", ev->payload_json ? ev->payload_json : "{}");
    } else if (strcmp(ev->type, "claim_scored") == 0) {
        snprintf(c->claim, sizeof c->claim, "%s", ev->payload_json ? ev->payload_json : "{}");
    } else if (strcmp(ev->type, "result_ranked") == 0 && c->n_urls < 8) {
        char u[1024];
        jget(ev->payload_json ? ev->payload_json : "{}", strlen(ev->payload_json ? ev->payload_json : "{}"), "url", u, sizeof u);
        if (u[0]) snprintf(c->urls[c->n_urls++], 1024, "%s", u);
    }
    return 0;
}

static void build_oai_content(const oai_ctx_t *c, char *out, size_t cap) {
    char ev_status[64] = {0}, ans_status[64] = {0}, search_status[64] = {0};
    jget(c->completed, strlen(c->completed), "evidence_status", ev_status, sizeof ev_status);
    jget(c->completed, strlen(c->completed), "answer_status", ans_status, sizeof ans_status);
    jget(c->completed, strlen(c->completed), "search_status", search_status, sizeof search_status);
    if (strcmp(ans_status, "answer_generated") == 0) {
        snprintf(out, cap, "%s", "(answer unavailable)");
        return;
    }
    long sup = 0, con = 0, grp = 0;
    if (c->claim[0]) {
        char b[16];
        jget(c->claim, strlen(c->claim), "support", b, sizeof b); sup = strtol(b, NULL, 10);
        jget(c->claim, strlen(c->claim), "contradict", b, sizeof b); con = strtol(b, NULL, 10);
        jget(c->claim, strlen(c->claim), "independent_groups", b, sizeof b); grp = strtol(b, NULL, 10);
    }
    size_t o = 0;
    o += (size_t)snprintf(out + o, cap - o, "Search %s. Evidence: %s. Supporting claims: %ld, "
        "contradicting: %ld, independent groups: %ld.",
        search_status[0] ? search_status : "completed",
        ev_status[0] ? ev_status : "not_collected", sup, con, grp);
    if (c->n_urls > 0) {
        o += (size_t)snprintf(out + o, cap - o, " Top sources:");
        for (int i = 0; i < c->n_urls && o < cap; i++)
            o += (size_t)snprintf(out + o, cap - o, "\n- %s", c->urls[i]);
    }
}

static void handle_chat_completions(int fd, ms_db_t *db, search_provider_t *provider,
                                    const char *body, size_t blen) {
    char content[4096];
    if (!json_last_user(body, blen, content, sizeof content) || !content[0]) {
        send_json(fd, 400, "Bad Request", "{\"error\":{\"message\":\"missing user message\"}}");
        return;
    }
    char sbuf[16] = {0};
    if (jget(body, blen, "stream", sbuf, sizeof sbuf) && strcmp(sbuf, "true") == 0) {
        send_json(fd, 400, "Bad Request", "{\"error\":{\"message\":\"streaming not supported\"}}");
        return;
    }
    char model[64] = "msearch";
    jget(body, blen, "model", model, sizeof model);

    agent_t *a = agent_create(db, provider);
    agent_request_t ar;
    memset(&ar, 0, sizeof ar);
    ar.request_id = "openai";
    ar.mode = MS_MODE_RESEARCH;
    ar.input_text.ptr = content;
    ar.input_text.len = strlen(content);
    ar.max_queries = 4;
    ar.max_results_per_query = 10;
    ar.max_seconds = 30;
    ar.max_bytes = 4u * 1024u * 1024u;
    ar.use_memory = 1;

    oai_ctx_t oc;
    memset(&oc, 0, sizeof oc);
    agent_run(a, &ar, oai_collect, &oc);
    agent_destroy(a);

    char answer[8192], econtent[8192];
    build_oai_content(&oc, answer, sizeof answer);
    json_escape(answer, econtent, sizeof econtent);
    char resp[16384];
    snprintf(resp, sizeof resp,
        "{\"id\":\"chatcmpl-local\",\"object\":\"chat.completion\",\"created\":%ld,"
        "\"model\":\"%s\",\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\","
        "\"content\":\"%s\"},\"finish_reason\":\"stop\"}],\"usage\":{\"prompt_tokens\":0,"
        "\"completion_tokens\":0,\"total_tokens\":0}}",
        (long)time(NULL), model, econtent);
    send_json(fd, 200, "OK", resp);
}

/* Handle one request; returns after responding. */
static void handle(int fd, ms_db_t *db, search_provider_t *provider,
                   const char *mem_path) {
    char req[MAX_REQ];
    char method[8] = {0}, path[2048] = {0}, query[4096] = {0};
    char *body = NULL; size_t body_len = 0;
    int rr = read_request(fd, req, sizeof req, method, sizeof method,
                          path, sizeof path, query, sizeof query, &body, &body_len);
    if (rr == -2) { send_json(fd, 413, "Payload Too Large", "{\"ok\":false}"); return; }
    if (rr != 0) { send_json(fd, 400, "Bad Request", "{\"ok\":false}"); return; }
    int is_post = strcmp(method, "POST") == 0;

    if (strcmp(path, "/crawl") == 0 && is_post) { handle_crawl_post(fd, mem_path, body, body_len); return; }
    if (strcmp(path, "/crawl/status") == 0) { handle_crawl_status(fd, mem_path); return; }
    if (strcmp(path, "/scrape") == 0 && is_post) { handle_scrape_post(fd, mem_path, body, body_len); return; }
    if (strcmp(path, "/registry/status") == 0) { handle_registry_status(fd, mem_path); return; }
    if (strcmp(path, "/v1/models") == 0 && !is_post) {
        send_json(fd, 200, "OK",
            "{\"object\":\"list\",\"data\":[{\"id\":\"msearch\",\"object\":\"model\","
            "\"owned_by\":\"local\"}]}");
        return;
    }
    if (strcmp(path, "/v1/chat/completions") == 0 && is_post) {
        handle_chat_completions(fd, db, provider, body, body_len);
        return;
    }

    /* extract q= param (minimal, no url-decode beyond %20) */
    char text[4096] = {0};
    char *qp = strstr(query, "q=");
    if (qp) {
        qp += 2; size_t i = 0;
        while (*qp && *qp != '&' && i < sizeof text - 1) {
            if (*qp == '%' && qp[1] && qp[2]) { text[i++] = (char)strtol(qp + 1, NULL, 16); qp += 3; }
            else if (*qp == '+') { text[i++] = ' '; qp++; }
            else text[i++] = *qp++;
        }
        text[i] = 0;
    }

    char header[256];
    int hl = snprintf(header, sizeof header,
        "HTTP/1.1 200 OK\r\nContent-Type: application/x-ndjson\r\n\r\n");
    write_all(fd, header, (size_t)hl);

    if (text[0]) {
        agent_t *a = agent_create(db, provider);
        agent_request_t ar; memset(&ar, 0, sizeof ar);
        ar.request_id = "http";
        /* mode param: rank (default) | investigate | research */
        ar.mode = MS_MODE_RANK;
        if (strstr(query, "mode=investigate")) ar.mode = MS_MODE_INVESTIGATE;
        else if (strstr(query, "mode=research")) ar.mode = MS_MODE_RESEARCH;
        ar.input_text.ptr = text; ar.input_text.len = strlen(text);
        ar.max_queries = 4; ar.max_results_per_query = 10;
        ar.max_seconds = 30; ar.max_bytes = 4u * 1024u * 1024u;
        ar.use_memory = 1; ar.model_enabled = 0;
        resp_ctx_t rc = { fd };
        agent_run(a, &ar, http_emit, &rc);
        agent_destroy(a);
    }
}

int http_serve(const char *mem_path, int port, volatile int *cancel) {
    (void)cancel;
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) { fprintf(stderr, "WSAStartup failed\n"); return 1; }
#else
    signal(SIGINT, on_int);
    signal(SIGPIPE, SIG_IGN);
#endif
    db_memory_init(mem_path);
    ms_db_t *db = NULL; int mem_ok = 0;
    if (db_session_open(&db, mem_path, &mem_ok) != 0) { fprintf(stderr, "db failed\n"); return 1; }
    search_provider_t *provider = search_provider_create(NULL, db);
    if (!provider) { fprintf(stderr, "no provider\n"); db_close(db); return 1; }

    int srv = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1; setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
    struct sockaddr_in addr; memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET; addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons((unsigned short)port);
    if (bind(srv, (struct sockaddr *)&addr, sizeof addr) != 0 || listen(srv, 8) != 0) {
        perror("bind/listen"); provider->close(provider); db_close(db); return 1;
    }
    fprintf(stderr, "msearch http on http://127.0.0.1:%d\n", port);
    while (!g_stop) {
        int c = accept(srv, NULL, NULL);
        if (c < 0) continue;
        /* Bounded wait so a slow client cannot block the server indefinitely. */
        struct timeval tv; tv.tv_sec = 5; tv.tv_usec = 0;
        setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, (const char *)&tv, sizeof tv);
        setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, (const char *)&tv, sizeof tv);
        handle(c, db, provider, mem_path);
        close(c);
    }
    close(srv);
    provider->close(provider);
    db_close(db);
    return 0;
}