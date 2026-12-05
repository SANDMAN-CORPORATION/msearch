/* Uses the fetch test seam (no network) to verify DS connectors store pages. */
#include "ds.h"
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
    const char *p = "msearch_test_ds.db";
    remove(p);
    db_memory_init(p);
    fetch_set_ops(fake_fetch);

    g_body = "{\"result\":{\"results\":[{\"title\":\"Climate Data\",\"notes\":\"daily records\",\"url\":\"https://data.gov/x\"}]}}";
    CK(ds_datagov("climate", 1, p) == 0, "data.gov ok");
    CK(pages(p) >= 1, "data.gov stored a page");

    g_body = "<?xml?><feed><entry><title>WASI</title><summary>a model</summary><id>http://arxiv.org/abs/1</id></entry></feed>";
    CK(ds_arxiv("wasi", 1, p) == 0, "arxiv ok");

    fetch_set_ops(NULL);
    remove(p);
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_ds: ok\n");
    return 0;
}