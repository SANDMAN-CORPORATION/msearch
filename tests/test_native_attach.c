/* Regression: native search must work when the corpus is ATTACHed as "mem"
   (the query path). Before the fix this failed with "no such table: page". */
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

int main(void) {
    const char *p = "msearch_test_native_attach.db";
    remove(p);
    if (db_memory_init(p) != 0) { printf("init fail\n"); return 1; }

    ms_db_t *db = NULL;
    if (db_corpus_open_rw(p, &db) != 0) { printf("open fail\n"); return 1; }

    corpus_page_t pg;
    memset(&pg, 0, sizeof pg);
    pg.canonical_url = "https://example.com/a";
    pg.final_url = pg.canonical_url;
    pg.title = "Example";
    pg.status_code = 200;
    pg.content_type = "text/html";
    pg.bytes = 100;
    pg.content_hash = "abc123";
    pg.host = "example.com";
    pg.path_key = "a";
    const char *ps[] = { "wasi component model example passage" };
    pg.passages = ps;
    pg.passage_count = 1;
    int64_t pid = 0;
    CK(db_acquire_page(db, &pg, &pid) == 0, "acquire page");
    CK(collection_label(db_handle(db), pid, "default") == 1, "label page default");
    db_close(db);

    ms_db_t *sess = NULL;
    int ok = 0;
    CK(db_session_open(&sess, p, &ok) == 0, "session open");
    CK(ok == 1, "corpus attached");

    search_provider_t *prov = search_provider_native(sess);
    CK(prov != NULL, "native provider");
    if (prov) {
        search_request_t req;
        memset(&req, 0, sizeof req);
        req.text = "wasi";
        req.max_results = 10;
        int n = 0;
        int rc = prov->execute(prov, &req, sink, &n);
        if (rc != 0)
            printf("  diag: rc=%d comp=%s code=%s msg=%s\n", rc,
                   prov->err_component ? prov->err_component : "?",
                   prov->err_code ? prov->err_code : "?",
                   prov->err_message ? prov->err_message : "?");
        CK(rc == 0, "execute ok");
        CK(n >= 1, "got >=1 result (mem. qualification works)");
        prov->close(prov);
    }
    db_close(sess);
    remove(p);
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_native_attach: ok\n");
    return 0;
}