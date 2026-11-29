#define _GNU_SOURCE
#include "db.h"
#include "search_provider.h"
#include "agent.h"
#include "ms_compat.h"
#include "ms_log.h"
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

/* Handle one GET request; returns after responding. */
static void handle(int fd, ms_db_t *db, search_provider_t *provider) {
    char req[8192]; ssize_t n = read(fd, req, sizeof req - 1);
    if (n <= 0) return;
    req[n] = 0;
    char *path = strstr(req, " ");
    if (!path) { write(fd, "HTTP/1.1 400 Bad Request\r\n\r\n", 26); return; }
    path++;
    char *q = strchr(path, '?');
    char query[4096] = {0};
    if (q) { char *sp = strchr(q, ' '); size_t l = sp ? (size_t)(sp - q - 1) : strlen(q + 1); if (l >= sizeof query) l = sizeof query - 1; memcpy(query, q + 1, l); query[l] = 0; }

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
    int one = 1; setsockopt(srv, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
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
        handle(c, db, provider);
        close(c);
    }
    close(srv);
    provider->close(provider);
    db_close(db);
    return 0;
}