#define _GNU_SOURCE
#include "db.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
    const char *path = "msearch_test_registry.db";
    unlink(path);
    if (db_memory_init(path) != 0) { fprintf(stderr, "init failed\n"); return 1; }

    ms_db_t *db = NULL;
    if (db_corpus_open_rw(path, &db) != 0) { fprintf(stderr, "open failed\n"); return 1; }

    /* isolate: acquire a page first */
    corpus_page_t cp0;
    memset(&cp0, 0, sizeof cp0);
    cp0.canonical_url = "https://z.test/first";
    cp0.final_url = "https://z.test/first";
    cp0.host = "z.test";
    cp0.path_key = "/";
    cp0.status_code = 200;
    cp0.content_type = "text/html";
    cp0.content_hash = "deadbeef";
    int ac0 = db_acquire_page(db, &cp0, NULL);
    if (ac0 != 0) fprintf(stderr, "first acquire rc=%d\n", ac0);
    CHECK(ac0 == 0);

    CHECK(registry_upsert(db, "https://a.test/x", "a.test", "Alpha Title",
                          "alpha description", "alpha beta", "click here", "discovery", 1) == 1);
    CHECK(registry_upsert(db, "https://b.test/y", "b.test", "Beta Title",
                          "beta gamma", "beta", "read more", "discovery", 2) == 1);
    /* update existing (no link row) */
    CHECK(registry_upsert(db, "https://a.test/x", "a.test", "Alpha Title 2",
                          "alpha description", "alpha beta", "click here", "discovery", 1) == 1);

    source_registry_t rows[16];
    int n = registry_candidates(db, "alpha", 10, rows, 16);
    CHECK(n == 2);
    /* alpha row should rank first for query "alpha" */
    CHECK(strstr(rows[0].url, "a.test") != NULL);
    CHECK(rows[0].relevance > rows[1].relevance);

    /* mark scraped -> excluded from candidates, present in top */
    CHECK(registry_mark_scraped(db, "https://a.test/x", "ok") == 0);
    n = registry_candidates(db, "alpha", 10, rows, 16);
    CHECK(n == 1);
    CHECK(strstr(rows[0].url, "b.test") != NULL);
    n = registry_top(db, "alpha", 10, rows, 16);
    CHECK(n == 2);
    int saw_scraped = 0;
    for (int i = 0; i < n; i++) if (rows[i].scraped) saw_scraped = 1;
    CHECK(saw_scraped);

    /* skip if already in link (created via db_acquire_page) */
    corpus_page_t cp;
    memset(&cp, 0, sizeof cp);
    cp.canonical_url = "https://c.test/z";
    cp.final_url = "https://c.test/z";
    cp.host = "c.test";
    cp.path_key = "/";
    cp.status_code = 200;
    cp.content_type = "text/html";
    cp.content_hash = "deadbeef";
    int ac = db_acquire_page(db, &cp, NULL);
    if (ac != 0) fprintf(stderr, "acquire rc=%d\n", ac);
    CHECK(ac == 0);
    CHECK(registry_upsert(db, "https://c.test/z", "c.test", "Zed", NULL, NULL, NULL, "discovery", 0) == 0);

    db_close(db);
    unlink(path);
    printf(fails ? "test_registry: %d failures\n" : "test_registry: ok\n", fails);
    return fails ? 1 : 0;
}