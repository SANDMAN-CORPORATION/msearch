#include "agent.h"
#include "agent_cap.h"
#include "db.h"
#include "search_provider.h"
#include "collections.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

typedef struct { int n; char last[64]; } capctx_t;

static int cap_emit(void *v, const agent_cap_event_t *e) {
    capctx_t *c = v;
    c->n++;
    snprintf(c->last, sizeof c->last, "%s", e->type);
    return 0;
}

static long long add_page(ms_db_t *db, const char *url, const char *host,
                          const char *passage) {
    corpus_page_t pg;
    memset(&pg, 0, sizeof pg);
    pg.canonical_url = url; pg.final_url = url; pg.title = "T";
    pg.status_code = 200; pg.content_type = "text/html";
    pg.bytes = 100; pg.content_hash = "h"; pg.host = host; pg.path_key = "p";
    const char *ps[] = { passage };
    pg.passages = ps; pg.passage_count = 1;
    int64_t pid = 0;
    if (db_acquire_page(db, &pg, &pid) != 0) return 0;
    collection_label(db_handle(db), pid, "default");
    return pid;
}

int main(void) {
    const char *p = "msearch_test_agent_cap.db";
    remove(p);
    if (db_memory_init(p) != 0) { printf("init fail\n"); return 1; }
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(p, &db) != 0) { printf("open fail\n"); return 1; }

    add_page(db, "https://a.test/x", "a.test",
             "the sky is blue today and it is clear across the whole horizon");

    /* Reopen as a session DB with the corpus ATTACHed as "mem": the native
       provider and agent turn persistence only operate in that mode (a bare
       corpus handle makes native search return zero candidates). */
    db_close(db);
    int mem_ok = 0;
    if (db_session_open(&db, p, &mem_ok) != 0 || !mem_ok) {
        printf("session open fail\n"); return 1;
    }

    search_provider_t *prov = search_provider_native(db);
    CK(prov != NULL, "native provider");
    agent_t *a = agent_create(db, prov);
    CK(a != NULL, "agent");

    agent_cap_request_t req;
    capctx_t c;

    memset(&req, 0, sizeof req);
    snprintf(req.request_id, sizeof req.request_id, "t1"); req.op = MS_CAP_SEARCH;
    req.input.ptr = "sky"; req.input.len = 3; req.max_results = 10; req.max_seconds = 5;
    c.n = 0; c.last[0] = 0;
    CK(agent_cap_invoke(a, &req, cap_emit, &c) == 0, "search ok");
    CK(c.n > 0, "search emitted events");

    memset(&req, 0, sizeof req);
    snprintf(req.request_id, sizeof req.request_id, "t2"); req.op = MS_CAP_RETRIEVAL;
    req.input.ptr = "sky"; req.input.len = 3; req.max_results = 10;
    c.n = 0;
    CK(agent_cap_invoke(a, &req, cap_emit, &c) == 0, "retrieval ok");

    memset(&req, 0, sizeof req);
    snprintf(req.request_id, sizeof req.request_id, "t3"); req.op = MS_CAP_EVIDENCE;
    req.input.ptr = "sky"; req.input.len = 3;
    c.n = 0;
    CK(agent_cap_invoke(a, &req, cap_emit, &c) == 0, "evidence ok");

    memset(&req, 0, sizeof req);
    snprintf(req.request_id, sizeof req.request_id, "t4"); req.op = MS_CAP_JOB_STATUS;
    c.n = 0;
    CK(agent_cap_invoke(a, &req, cap_emit, &c) == 0, "job_status ok");

    memset(&req, 0, sizeof req);
    snprintf(req.request_id, sizeof req.request_id, "t5"); req.op = MS_CAP_EXPLANATION;
    req.input.ptr = "sky"; req.input.len = 3; req.max_results = 10;
    c.n = 0;
    CK(agent_cap_invoke(a, &req, cap_emit, &c) == 0, "explanation ok");

    memset(&req, 0, sizeof req);
    snprintf(req.request_id, sizeof req.request_id, "t6"); req.op = MS_CAP_EXPORT;
    req.file = "msearch_test_cap_out.csv"; req.format = "csv";
    c.n = 0;
    CK(agent_cap_invoke(a, &req, cap_emit, &c) == 0, "export ok");
    FILE *f = fopen("msearch_test_cap_out.csv", "r");
    CK(f != NULL, "export file exists");
    if (f) fclose(f);
    remove("msearch_test_cap_out.csv");

    agent_destroy(a);
    prov->close(prov);
    db_close(db);
    remove(p);
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_agent_cap: ok\n");
    return 0;
}
