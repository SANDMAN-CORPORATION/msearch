/* Regression: collection + boilerplate filtering must apply BEFORE the LIMIT
   in the native candidate CTE (Task 16). */
#include "db.h"
#include "collections.h"
#include "search_provider.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

static int sink(void *ctx, const search_result_t *r) {
    (void)r;
    (*(int *)ctx)++;
    return 0;
}

static int64_t add_page(ms_db_t *db, const char *url, const char *passage,
                        const char *coll) {
    corpus_page_t pg;
    memset(&pg, 0, sizeof pg);
    pg.canonical_url = url; pg.final_url = url; pg.title = "T";
    pg.status_code = 200; pg.content_type = "text/html";
    pg.bytes = 100; pg.content_hash = "h";
    pg.host = "example.com"; pg.path_key = "p";
    const char *ps[] = { passage };
    pg.passages = ps; pg.passage_count = 1;
    int64_t pid = 0;
    if (db_acquire_page(db, &pg, &pid) != 0) return 0;
    collection_label(db_handle(db), pid, coll);
    return pid;
}

int main(void) {
    const char *p = "msearch_test_native_coll.db";
    remove(p);
    if (db_memory_init(p) != 0) { printf("init fail\n"); return 1; }
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(p, &db) != 0) { printf("open fail\n"); return 1; }

    int64_t a = add_page(db, "https://example.com/a",
                         "wasi component model default passage", "default");
    add_page(db, "https://example.com/b",
             "wasi component model other passage", "other");
    CK(a > 0, "page a acquired");
    db_close(db);

    ms_db_t *sess = NULL; int ok = 0;
    CK(db_session_open(&sess, p, &ok) == 0 && ok == 1, "session open");

    search_provider_t *prov = search_provider_native(sess);
    CK(prov != NULL, "native provider");
    if (prov) {
        search_request_t req; memset(&req, 0, sizeof req);
        req.text = "wasi"; req.max_results = 10;
        int n = 0;
        CK(prov->execute(prov, &req, sink, &n) == 0, "exec ok");
        CK(n == 1, "only active-collection result returned");
        prov->close(prov);
    }

    /* Flag page a's passage as boilerplate: it must drop out of default search. */
    ms_db_t *rw = NULL;
    CK(db_corpus_open_rw(p, &rw) == 0, "rw open");
    sqlite3_exec(db_handle(rw), "UPDATE passage SET boilerplate=1 WHERE page_id=1", NULL, NULL, NULL);
    db_close(rw);

    prov = search_provider_native(sess);
    if (prov) {
        search_request_t req; memset(&req, 0, sizeof req);
        req.text = "wasi"; req.max_results = 10;
        int n = 0;
        CK(prov->execute(prov, &req, sink, &n) == 0, "exec2 ok");
        CK(n == 0, "boilerplate excluded from default search");
        prov->close(prov);
    }

    db_close(sess);
    remove(p);
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_native_coll: ok\n");
    return 0;
}