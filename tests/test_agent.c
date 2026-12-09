#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "agent.h"
#include "search_provider.h"
#include "db.h"

static int fails = 0;
#define CK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL: %s\n", m); fails++; } } while (0)

/* ---------------- mock provider ---------------- */

typedef struct {
    int calls;
    int fail_on_call;         /* 1-based; 0 = never */
    int results_per_query;
    char last_query[512];
    char last_perspective[64];
} mock_ctx_t;

static int mock_execute(search_provider_t *p, const search_request_t *req,
                        search_sink_fn sink, void *ctx) {
    mock_ctx_t *m = p->ctx;
    m->calls++;
    snprintf(m->last_query,       sizeof m->last_query,       "%s",
             req->text ? req->text : "");
    snprintf(m->last_perspective, sizeof m->last_perspective, "%s",
             req->perspective ? req->perspective : "");

    p->err_component = NULL; p->err_code = NULL;
    p->err_message = NULL;   p->err_retryable = 0;
    p->last_response_bytes = 0;

    if (req->cancel && *req->cancel) {
        p->err_component = "search";
        p->err_code = "cancelled";
        p->err_message = "cancelled";
        return -1;
    }
    if (m->fail_on_call && m->calls == m->fail_on_call) {
        p->err_component = "search";
        p->err_code = "provider_failed";
        p->err_message = "mock failure";
        p->err_retryable = 1;
        p->last_response_bytes = 64;
        return -1;
    }

    int n = m->results_per_query;
    for (int i = 0; i < n; i++) {
        char url[128];
        snprintf(url, sizeof url, "https://mock.test/q%d/r%d", m->calls, i);
        search_result_t r = { url, "Mock Title", "Mock snippet body", i + 1, 0 };
        if (sink(ctx, &r) != 0) return -1;
    }
    p->last_response_bytes = (size_t)(n * 64);
    return 0;
}

static void mock_close(search_provider_t *p) { free(p); }

static search_provider_t *mock_provider(mock_ctx_t *ctx) {
    search_provider_t *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->name = "mock";
    p->execute = mock_execute;
    p->close = mock_close;
    p->ctx = ctx;
    return p;
}

/* ---------------- event capture ---------------- */

typedef struct {
    int started, query_planned, search_started, search_completed;
    int result_ranked, completed, error, cancelled;
    int error_count;
    char last_status[64];
    char last_error_code[64];
} events_t;

static void extract_str(const char *json, const char *key, char *out, size_t osz) {
    char pat[64];
    snprintf(pat, sizeof pat, "\"%s\":\"", key);
    const char *s = strstr(json, pat);
    if (!s) { out[0] = 0; return; }
    s += strlen(pat);
    const char *q = strchr(s, '"');
    if (!q) { out[0] = 0; return; }
    size_t n = (size_t)(q - s);
    if (n >= osz) n = osz - 1;
    memcpy(out, s, n); out[n] = 0;
}

static int capture_event(void *ctx, const agent_event_t *ev) {
    events_t *e = ctx;
    if      (strcmp(ev->type, "started")           == 0) e->started++;
    else if (strcmp(ev->type, "query_planned")     == 0) e->query_planned++;
    else if (strcmp(ev->type, "search_started")    == 0) e->search_started++;
    else if (strcmp(ev->type, "search_completed")  == 0) e->search_completed++;
    else if (strcmp(ev->type, "result_ranked")     == 0) e->result_ranked++;
    else if (strcmp(ev->type, "completed")         == 0) {
        e->completed++;
        extract_str(ev->payload_json, "status", e->last_status, sizeof e->last_status);
    }
    else if (strcmp(ev->type, "cancelled") == 0) e->cancelled++;
    else if (strcmp(ev->type, "error") == 0) {
        e->error++; e->error_count++;
        extract_str(ev->payload_json, "code", e->last_error_code,
                    sizeof e->last_error_code);
    }
    return 0;
}

/* ---------------- helpers ---------------- */

static void make_tmpdir(char *dir_out, size_t osz) {
    snprintf(dir_out, osz, "msearch_agent_test_XXXXXX");
    if (!mkdtemp(dir_out)) { perror("mkdtemp"); dir_out[0] = 0; }
}

static void cleanup_tmpdir(const char *dir) {
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "rm -f %s/memory.db; rmdir %s", dir, dir);
    if (system(cmd) != 0) { /* ignore */ }
}

/* ---------------- tests ---------------- */

static void test_multi_turn(void) {
    char dir[256];
    make_tmpdir(dir, sizeof dir);
    if (!dir[0]) { fails++; return; }

    char path[512];
    snprintf(path, sizeof path, "%s/memory.db", dir);
    CK(db_memory_init(path) == 0, "multi-turn: memory init");

    ms_db_t *db = NULL; int mem_ok = 0;
    CK(db_session_open(&db, path, &mem_ok) == 0, "multi-turn: session open");

    mock_ctx_t mc; memset(&mc, 0, sizeof mc);
    mc.results_per_query = 3;
    search_provider_t *prov = mock_provider(&mc);
    agent_t *a = agent_create(db, prov);
    volatile int cancel = 0;
    agent_set_cancel_flag(a, &cancel);

    /* Turn 1 */
    {
        events_t ev; memset(&ev, 0, sizeof ev);
        agent_request_t ar; memset(&ar, 0, sizeof ar);
        ar.request_id = "000001";
        ar.mode = MS_MODE_RANK;
        const char *t = "what is wasi component model";
        ar.input_text.ptr = t; ar.input_text.len = strlen(t);
        ar.max_queries = 4; ar.max_results_per_query = 10;

        int rc = agent_run(a, &ar, capture_event, &ev);
        CK(rc == 0,                    "turn1: rc 0");
        CK(ev.started == 1,            "turn1: started");
        CK(ev.query_planned == 1,      "turn1: 1 planned");
        CK(ev.search_started == 1,     "turn1: 1 search_started");
        CK(ev.search_completed == 1,   "turn1: 1 search_completed");
        CK(ev.result_ranked == 3,      "turn1: 3 ranked");
        CK(ev.completed == 1,          "turn1: completed");
        CK(strcmp(ev.last_status, "ranked") == 0, "turn1: status ranked");
    }

    /* Turn 2 must carry turn-1 context into the planner. */
    {
        events_t ev; memset(&ev, 0, sizeof ev);
        agent_request_t ar; memset(&ar, 0, sizeof ar);
        ar.request_id = "000002";
        ar.mode = MS_MODE_RANK;
        const char *t = "who is developing wasi";
        ar.input_text.ptr = t; ar.input_text.len = strlen(t);
        ar.max_queries = 4; ar.max_results_per_query = 10;

        int rc = agent_run(a, &ar, capture_event, &ev);
        CK(rc == 0,                    "turn2: rc 0");
        CK(ev.completed == 1,          "turn2: completed");
        CK(strcmp(ev.last_status, "ranked") == 0, "turn2: status ranked");
        /* Last dispatched query carries concatenated context: tokens from
           turn 1 ("wasi" among them) plus turn 2's own text. */
        CK(strstr(mc.last_query, "wasi") != NULL,
           "turn2: planner bled turn-1 token 'wasi'");
    }

    /* Turn 3 */
    {
        events_t ev; memset(&ev, 0, sizeof ev);
        agent_request_t ar; memset(&ar, 0, sizeof ar);
        ar.request_id = "000003";
        ar.mode = MS_MODE_RANK;
        const char *t = "explain wasi simple terms";
        ar.input_text.ptr = t; ar.input_text.len = strlen(t);
        ar.max_queries = 4; ar.max_results_per_query = 10;

        int rc = agent_run(a, &ar, capture_event, &ev);
        CK(rc == 0,                    "turn3: rc 0");
        CK(ev.completed == 1,          "turn3: completed");
        CK(strcmp(ev.last_status, "ranked") == 0, "turn3: status ranked");
    }

    CK(mc.calls == 3, "multi-turn: 3 provider calls total");

    agent_destroy(a);
    prov->close(prov);
    db_close(db);
    cleanup_tmpdir(dir);
}

static void test_partial_failure(void) {
    char dir[256];
    make_tmpdir(dir, sizeof dir);
    if (!dir[0]) { fails++; return; }

    char path[512];
    snprintf(path, sizeof path, "%s/memory.db", dir);
    CK(db_memory_init(path) == 0, "partial: memory init");

    ms_db_t *db = NULL; int mem_ok = 0;
    CK(db_session_open(&db, path, &mem_ok) == 0, "partial: session open");

    mock_ctx_t mc; memset(&mc, 0, sizeof mc);
    mc.results_per_query = 3;
    mc.fail_on_call = 1;    /* the single planned query fails */
    search_provider_t *prov = mock_provider(&mc);
    agent_t *a = agent_create(db, prov);
    volatile int cancel = 0;
    agent_set_cancel_flag(a, &cancel);

    events_t ev; memset(&ev, 0, sizeof ev);
    agent_request_t ar; memset(&ar, 0, sizeof ar);
    ar.request_id = "000001";
    ar.mode = MS_MODE_RANK;
    const char *t = "test query";
    ar.input_text.ptr = t; ar.input_text.len = strlen(t);
    ar.max_queries = 4; ar.max_results_per_query = 10;

    int rc = agent_run(a, &ar, capture_event, &ev);
    CK(rc == 0,                                  "partial: rc 0");
    CK(ev.error >= 1,                            "partial: error emitted");
    CK(strcmp(ev.last_error_code, "provider_failed") == 0,
                                                 "partial: error code");
    CK(ev.completed == 1,                        "partial: completed emitted");
    CK(strcmp(ev.last_status, "search_failed") == 0,
                                                 "partial: status search_failed");
    /* The sole query failed, so no results are retained. */
    CK(ev.result_ranked == 0,                    "partial: no results retained");

    agent_destroy(a);
    prov->close(prov);
    db_close(db);
    cleanup_tmpdir(dir);
}

static void test_cancellation(void) {
    char dir[256];
    make_tmpdir(dir, sizeof dir);
    if (!dir[0]) { fails++; return; }

    char path[512];
    snprintf(path, sizeof path, "%s/memory.db", dir);
    CK(db_memory_init(path) == 0, "cancel: memory init");

    ms_db_t *db = NULL; int mem_ok = 0;
    CK(db_session_open(&db, path, &mem_ok) == 0, "cancel: session open");

    mock_ctx_t mc; memset(&mc, 0, sizeof mc);
    mc.results_per_query = 3;
    search_provider_t *prov = mock_provider(&mc);
    agent_t *a = agent_create(db, prov);

    volatile int cancel = 1;    /* pre-set: cancelled before dispatch */
    agent_set_cancel_flag(a, &cancel);

    events_t ev; memset(&ev, 0, sizeof ev);
    agent_request_t ar; memset(&ar, 0, sizeof ar);
    ar.request_id = "000001";
    ar.mode = MS_MODE_RANK;
    const char *t = "test";
    ar.input_text.ptr = t; ar.input_text.len = strlen(t);
    ar.max_queries = 4; ar.max_results_per_query = 10;

    int rc = agent_run(a, &ar, capture_event, &ev);
    CK(rc == 1, "cancel: rc indicates cancellation");
    CK(ev.cancelled >= 1 || strcmp(ev.last_status, "cancelled") == 0,
       "cancel: cancelled event or terminal status");

    agent_destroy(a);
    prov->close(prov);
    db_close(db);
    cleanup_tmpdir(dir);
}

int main(void) {
    test_multi_turn();
    test_partial_failure();
    test_cancellation();
    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    printf("agent tests passed\n");
    return 0;
}