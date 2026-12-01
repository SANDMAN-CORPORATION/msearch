#define _GNU_SOURCE
#include "db.h"
#include "search_provider.h"
#include "agent.h"
#include "crawl.h"
#include "relevance.h"
#include "intensity.h"
#include "ms_compat.h"
#include "ms_log.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>

static volatile sig_atomic_t g_stop = 0;
static void on_int(int s) { (void)s; g_stop = 1; }

typedef struct { int fd; } resp_ctx_t;

static int http_emit(void *ctx, const agent_event_t *ev) {
    resp_ctx_t *r = ctx;
    char line[8192];
    snprintf(line, sizeof line,
        "{\"protocol\":\"msearch/0.1\",\"type\":\"event\",\"event\":\"%s\",\"data\":%s}\n",
        ev->type, ev->payload_json ? ev->payload_json : "{}");
    write(r->fd, line, strlen(line));
    return 0;
}

/* Minimal JSON string/number field extraction (no full parser needed). */
static void jstr(const char *js, const char *k, char *out, size_t cap) {
    out[0] = 0;
    char pat[64]; snprintf(pat, sizeof pat, "\"%s\"", k);
    const char *p = strstr(js, pat);
    if (!p) return;
    p = strchr(p + strlen(pat), ':');
    if (!p) return;
    p++;
    while (*p == ' ' || *p == ':') p++;
    if (*p != '"') return;
    p++;
    size_t j = 0;
    for (; *p && j + 1 < cap; p++) {
        if (*p == '\\' && p[1]) { p++; out[j++] = *p; continue; }
        if (*p == '"') break;
        out[j++] = *p;
    }
    out[j] = 0;
}

static long jnum(const char *js, const char *k, long dflt) {
    char pat[64]; snprintf(pat, sizeof pat, "\"%s\"", k);
    const char *p = strstr(js, pat);
    if (!p) return dflt;
    p = strchr(p + strlen(pat), ':');
    if (!p) return dflt;
    p++;
    while (*p == ' ' || *p == ':') p++;
    return strtol(p, NULL, 10);
}

static void handle_crawl_post(int fd, const char *mem_path, const char *body) {
    char url[1024] = {0};
    jstr(body, "url", url, sizeof url);
    if (!url[0]) {
        write(fd, "HTTP/1.1 400 Bad Request\r\nContent-Type: application/json\r\n\r\n"
                  "{\"ok\":false,\"error\":\"missing url\"}", 80);
        return;
    }
    long depth = jnum(body, "depth", 4);
    long max_pages = jnum(body, "max_pages", 500);
    char scope[16] = "host";
    jstr(body, "scope", scope, sizeof scope);

    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) {
        write(fd, "HTTP/1.1 500 Internal Server Error\r\n\r\n", 38);
        return;
    }
    frontier_enqueue(db, url, 0, 1000000.0);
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
#endif
    char resp[1400];
    int rl = snprintf(resp, sizeof resp,
        "HTTP/1.1 202 Accepted\r\nContent-Type: application/json\r\n\r\n"
        "{\"ok\":true,\"url\":\"%s\",\"depth\":%ld,\"max_pages\":%ld,\"scope\":\"%s\"}",
        url, depth, max_pages, scope);
    write(fd, resp, rl);
}

static void handle_crawl_status(int fd, const char *mem_path) {
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) {
        write(fd, "HTTP/1.1 500 Internal Server Error\r\n\r\n", 38);
        return;
    }
    int p = frontier_count_state(db, 0), a = frontier_count_state(db, 1);
    int d = frontier_count_state(db, 2), f = frontier_count_state(db, 3);
    int s = frontier_count_state(db, 4);
    char resp[512];
    int rl = snprintf(resp, sizeof resp,
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n"
        "{\"pending\":%d,\"active\":%d,\"done\":%d,\"failed\":%d,\"skipped\":%d}",
        p, a, d, f, s);
    write(fd, resp, rl);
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

static void handle_scrape_post(int fd, const char *mem_path, const char *body) {
    char query[1024] = {0};
    jstr(body, "query", query, sizeof query);
    if (!query[0]) {
        write(fd, "HTTP/1.1 400 Bad Request\r\nContent-Type: application/json\r\n\r\n"
                  "{\"ok\":false,\"error\":\"missing query\"}", 80);
        return;
    }
    long intensity = jnum(body, "intensity", 2);
    if (intensity < 0) intensity = 0;
    if (intensity > 4) intensity = 4;
    intensity_preset_t ip = intensity_preset((int)intensity);
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) {
        write(fd, "HTTP/1.1 500 Internal Server Error\r\n\r\n", 38);
        return;
    }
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
    char resp[512];
    int rl = snprintf(resp, sizeof resp,
        "HTTP/1.1 202 Accepted\r\nContent-Type: application/json\r\n\r\n"
        "{\"ok\":true,\"promoted\":%d,\"query\":\"%s\"}", n, query);
    write(fd, resp, rl);
}

static void handle_registry_status(int fd, const char *mem_path) {
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) {
        write(fd, "HTTP/1.1 500 Internal Server Error\r\n\r\n", 38);
        return;
    }
    sqlite3 *h = db_handle(db);
    long total = count(h, "SELECT COUNT(*) FROM source_registry");
    long scraped = count(h, "SELECT COUNT(*) FROM source_registry WHERE scraped=1");
    long pending = total - scraped;
    char resp[512];
    int rl = snprintf(resp, sizeof resp,
        "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n"
        "{\"total\":%ld,\"scraped\":%ld,\"pending\":%ld}", total, scraped, pending);
    write(fd, resp, rl);
    db_close(db);
}

/* Handle one request; returns after responding. */
static void handle(int fd, ms_db_t *db, search_provider_t *provider,
                   const char *mem_path) {
    char req[8192]; ssize_t n = read(fd, req, sizeof req - 1);
    if (n <= 0) return;
    req[n] = 0;
    int is_post = strncmp(req, "POST", 4) == 0;

    char *sp = strchr(req, ' ');
    if (!sp) { write(fd, "HTTP/1.1 400 Bad Request\r\n\r\n", 26); return; }
    char *path = sp + 1;
    char *q = strchr(path, '?');
    char query[4096] = {0};
    if (q) { char *sp2 = strchr(q, ' '); size_t l = sp2 ? (size_t)(sp2 - q - 1) : strlen(q + 1); if (l >= sizeof query) l = sizeof query - 1; memcpy(query, q + 1, l); query[l] = 0; }
    char *pend = strchr(path, ' ');
    if (pend) *pend = 0;

    if (strcmp(path, "/crawl") == 0 && is_post) {
        char *body = strstr(req, "\r\n\r\n");
        body = body ? body + 4 : (char *)"";
        handle_crawl_post(fd, mem_path, body);
        return;
    }
    if (strcmp(path, "/crawl/status") == 0) {
        handle_crawl_status(fd, mem_path);
        return;
    }
    if (strcmp(path, "/scrape") == 0 && is_post) {
        char *body = strstr(req, "\r\n\r\n");
        body = body ? body + 4 : (char *)"";
        handle_scrape_post(fd, mem_path, body);
        return;
    }
    if (strcmp(path, "/registry/status") == 0) {
        handle_registry_status(fd, mem_path);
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
    write(fd, header, hl);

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
        handle(c, db, provider, mem_path);
        close(c);
    }
    close(srv);
    provider->close(provider);
    db_close(db);
    return 0;
}