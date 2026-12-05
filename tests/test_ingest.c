/* Uses the fetch test seam (no network) to verify ingest paths. */
#include "ingest.h"
#include "db.h"
#include "fetch.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

static const char *g_body;
static int fake_fetch(const char *url, fetch_result_t *out, long t, size_t mb,
                      volatile int *c, char *e, size_t es) {
    (void)t; (void)mb; (void)c; (void)e; (void)es;
    memset(out, 0, sizeof *out);
    out->final_url = strdup(url);
    out->status_code = 200;
    out->content_type = strdup("application/json");
    out->body = (unsigned char *)strdup(g_body);
    out->body_len = strlen(g_body);
    out->content_hash = strdup("deadbeef");
    return 0;
}

static long pages(const char *p) {
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(p, &db) != 0) return -1;
    sqlite3_stmt *st = NULL;
    long n = 0;
    if (sqlite3_prepare_v2(db_handle(db), "SELECT COUNT(*) FROM page", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    db_close(db);
    return n;
}

int main(void) {
    const char *p = "msearch_test_ingest.db";
    remove(p);
    db_memory_init(p);
    fetch_set_ops(fake_fetch);

    /* Empty CDX -> 0 records, no crash. */
    g_body = "";
    CK(ingest_commoncrawl("example.com/*", 5, NULL, p) == 0, "cc empty ok");

    /* Wikipedia summary -> 1 page. */
    g_body = "{\"extract\":\"WASI is a component model.\",\"title\":\"WASI\",\"content_urls\":{\"desktop\":{\"page\":\"https://en.wikipedia.org/wiki/WASI\"}}}";
    CK(ingest_wikipedia("WASI", "en", p) == 0, "wikipedia ok");
    CK(pages(p) >= 1, "wikipedia stored a page");

    fetch_set_ops(NULL);
    remove(p);
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_ingest: ok\n");
    return 0;
}