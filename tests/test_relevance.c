#define _GNU_SOURCE
#include "db.h"
#include "relevance.h"
#include "fetch.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void mk(fetch_result_t *o, const char *url, const char *body) {
    memset(o, 0, sizeof *o);
    o->final_url = strdup(url);
    o->status_code = 206;
    o->content_type = strdup("text/html");
    o->body = (unsigned char *)strdup(body);
    o->body_len = strlen(body);
    o->content_hash = strdup("deadbeef");
}

static int fake_range(const char *url, fetch_result_t *o, long s, long e,
                      long t, size_t mb, volatile int *c, char *err, size_t es) {
    (void)s; (void)e; (void)t; (void)mb; (void)c; (void)err; (void)es;
    if (strstr(url, "notitle"))
        mk(o, url, "<html><head><title>Alpha</title>"
                     "<meta name=\"description\" content=\"alpha description here\">"
                     "<meta name=\"keywords\" content=\"alpha,beta\"></head></html>");
    else
        mk(o, url, "");
    return 0;
}

int main(void) {
    const char *path = "msearch_test_relevance.db";
    unlink(path);
    char envbuf[256];
    snprintf(envbuf, sizeof envbuf, "MSEARCH_MEMORY=%s", path);
    putenv(envbuf);

    if (db_memory_init(path) != 0) { fprintf(stderr, "init failed\n"); return 1; }
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(path, &db) != 0) { fprintf(stderr, "open failed\n"); return 1; }

    /* empty registry -> 0 promoted, no network */
    fetch_range_set_ops(fake_range);
    CHECK(relevance_gate(db, "alpha", 0.2, 50, NULL) == 0);

    /* two candidates: one with metadata, one without (lazy fetch) */
    registry_upsert(db, "https://a.test/with", "a.test", "Alpha Title",
                    "alpha beta gamma", "alpha", "alpha link", "discovery", 1);
    registry_upsert(db, "https://b.test/notitle", "b.test", NULL, NULL, NULL, NULL, "discovery", 1);

    int promoted = relevance_gate(db, "alpha", 0.2, 50, NULL);
    CHECK(promoted >= 1);

    /* promoted URLs are now in the frontier */
    long pending = frontier_count_state(db, 0);
    CHECK(pending >= 1);

    /* the notitle row got a title via lazy fetch */
    source_registry_t rows[8];
    int n = registry_top(db, "alpha", 8, rows, 8);
    int saw_title = 0;
    for (int i = 0; i < n; i++)
        if (strstr(rows[i].url, "notitle") && rows[i].title[0]) saw_title = 1;
    CHECK(saw_title);

    db_close(db);
    fetch_range_set_ops(NULL);
    unlink(path);
    printf(fails ? "test_relevance: %d failures\n" : "test_relevance: ok\n", fails);
    return fails ? 1 : 0;
}