#define _GNU_SOURCE
#include "agent.h"
#include "collections.h"
#include "db.h"
#include "search_provider.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const char *g_types[64];
static int g_ntypes = 0;

static int collect(void *ctx, const agent_event_t *ev) {
    (void)ctx;
    if (g_ntypes < 64) g_types[g_ntypes++] = ev->type;
    return 0;
}

int main(void) {
    const char *path = "msearch_test_render.db";
    unlink(path);
    char envbuf[256];
    snprintf(envbuf, sizeof envbuf, "MSEARCH_MEMORY=%s", path);
    putenv(envbuf);

    if (db_memory_init(path) != 0) { fprintf(stderr, "init failed\n"); return 1; }
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(path, &db) != 0) { fprintf(stderr, "open failed\n"); return 1; }

    const char *passages[] = { "alpha beta gamma delta epsilon zeta eta theta iota kappa" };
    corpus_page_t page;
    memset(&page, 0, sizeof page);
    page.canonical_url = "https://a.test/x";
    page.final_url = "https://a.test/x";
    page.host = "a.test";
    page.path_key = "/";
    page.status_code = 200;
    page.content_type = "text/html";
    page.content_hash = "deadbeef";
    page.passages = passages;
    page.passage_count = 1;
    int64_t pid = 0;
    CHECK(db_acquire_page(db, &page, &pid) == 0);
    collection_label(db_handle(db), pid, "default");
    db_close(db);

    /* Native search only runs against a session DB with the corpus ATTACHed
       as "mem" (see test_native_attach); a bare corpus handle yields zero
       candidates by design. */
    int mem_ok = 0;
    if (db_session_open(&db, path, &mem_ok) != 0 || !mem_ok) {
        fprintf(stderr, "session open failed\n"); return 1;
    }

    search_provider_t *prov = search_provider_native(db);
    agent_t *a = agent_create(db, prov);
    agent_request_t ar;
    memset(&ar, 0, sizeof ar);
    const char *q = "alpha beta";
    ar.request_id = "t";
    ar.mode = MS_MODE_RANK;
    ar.input_text.ptr = q;
    ar.input_text.len = strlen(q);
    ar.max_queries = 1;
    ar.max_results_per_query = 10;
    ar.max_seconds = 30;
    ar.max_bytes = 4u * 1024u * 1024u;
    ar.use_memory = 1;
    ar.source_count = 8;
    ar.intensity = 2;

    agent_run(a, &ar, collect, NULL);
    agent_destroy(a);
    prov->close(prov);

    int src = -1, res = -1;
    for (int i = 0; i < g_ntypes; i++) {
        if (strcmp(g_types[i], "source_ranked") == 0 && src < 0) src = i;
        if (strcmp(g_types[i], "result_ranked") == 0 && res < 0) res = i;
    }
    CHECK(src >= 0);
    CHECK(res >= 0);
    CHECK(src < res);   /* sources listed before results */

    db_close(db);
    unlink(path);
    printf(fails ? "test_render_source: %d failures\n" : "test_render_source: ok\n", fails);
    return fails ? 1 : 0;
}