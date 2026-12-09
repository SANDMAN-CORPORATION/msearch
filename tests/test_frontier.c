#define _GNU_SOURCE
#include "crawl.h"
#include "db.h"
#include "fetch.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void make_result(fetch_result_t *out, const char *url, const char *ct,
                        const char *body) {
    memset(out, 0, sizeof *out);
    out->final_url = strdup(url);
    out->status_code = 200;
    out->content_type = strdup(ct);
    out->body = (unsigned char *)strdup(body);
    out->body_len = strlen(body);
    out->content_hash = strdup("deadbeef");
}

static int fake_fetch(const char *url, fetch_result_t *out, long timeout_ms,
                      size_t max_bytes, volatile int *cancel, char *err,
                      size_t errsz) {
    (void)timeout_ms; (void)max_bytes; (void)cancel; (void)err; (void)errsz;
    if (strstr(url, "robots.txt")) { make_result(out, url, "text/plain", ""); return 0; }
    if (strcmp(url, "https://site.test/") == 0)
        { make_result(out, url, "text/html",
            "<html><head><title>Home</title></head><body>"
            "<a href='/a'>A</a><a href='/b'>B</a>"
            "<a href='https://other.test/x'>ext</a></body></html>"); return 0; }
    if (strcmp(url, "https://site.test/a") == 0)
        { make_result(out, url, "text/html", "<html><head><title>A</title></head><body>alpha bravo charlie delta echo foxtrot golf hotel</body></html>"); return 0; }
    if (strcmp(url, "https://site.test/b") == 0)
        { make_result(out, url, "text/html", "<html><head><title>B</title></head><body>zebra yellow xray whisky victor uniform tango sierra</body></html>"); return 0; }
    snprintf(err, errsz, "unexpected url %s", url);
    return -1;
}

static long count(sqlite3 *h, const char *sql) {
    sqlite3_stmt *st = NULL;
    long c = -1;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) c = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    return c;
}

int main(void) {
    const char *path = "msearch_test_frontier.db";
    unlink(path);
    char envbuf[256];
    snprintf(envbuf, sizeof envbuf, "MSEARCH_MEMORY=%s", path);
    putenv(envbuf);
    fetch_set_ops(fake_fetch);

    crawl_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.max_depth = 1;
    cfg.max_pages = 10;
    cfg.workers = 1;
    cfg.delay_ms = 0;
    cfg.scope = "host";

    int rc = crawl_site_ex("https://site.test/", &cfg, NULL, NULL, NULL);
    if (rc != 0) { fprintf(stderr, "crawl rc=%d\n", rc); return 1; }

    ms_db_t *db = NULL;
    if (db_corpus_open_rw(path, &db) != 0) { fprintf(stderr, "open failed\n"); return 1; }
    sqlite3 *h = db_handle(db);

    long pages = count(h, "SELECT COUNT(*) FROM page");
    if (pages != 3) { fprintf(stderr, "pages != 3 (got %ld)\n", pages); return 1; }
    long edges = count(h, "SELECT COUNT(*) FROM edge");
    if (edges != 2) { fprintf(stderr, "edges != 2 (got %ld)\n", edges); return 1; }
    long done = frontier_count_state(db, 2);
    if (done != 3) { fprintf(stderr, "done != 3 (got %ld)\n", done); return 1; }
    long pending = frontier_count_state(db, 0);
    if (pending != 0) { fprintf(stderr, "pending != 0 (got %ld)\n", pending); return 1; }
    long ext = count(h, "SELECT COUNT(*) FROM frontier WHERE url LIKE '%other.test%'");
    if (ext != 0) { fprintf(stderr, "external url leaked into frontier\n"); return 1; }
    long pa = count(h, "SELECT COUNT(*) FROM passage p JOIN page pg ON pg.id=p.page_id "
                       "JOIN link l ON l.id=pg.link_id WHERE l.canonical_url='https://site.test/a'");
    if (pa < 1) { fprintf(stderr, "no passage for /a\n"); return 1; }

    /* Per-entry scope survives pop; owner takes a lease. */
    frontier_enqueue_scoped(db, "https://site.test/c", 0, 1.0, "host", "site.test");
    char pu[1024]; int pd = 0; char pscope[16] = {0}, pvalue[256] = {0};
    int got = frontier_pop_batch(db, &pu, &pd, &pscope, &pvalue, "owner-A", 1);
    if (got != 1 || strcmp(pscope, "host") != 0 || strcmp(pvalue, "site.test") != 0) {
        fprintf(stderr, "scope pop failed (got %d scope '%s' value '%s')\n", got, pscope, pvalue);
        return 1;
    }
    /* Lease: touch renews for the owner, fails for a wrong owner. */
    if (frontier_touch(db, "https://site.test/c", "owner-A") != 1) { fprintf(stderr, "touch owner failed\n"); return 1; }
    if (frontier_touch(db, "https://site.test/c", "owner-B") != 0) { fprintf(stderr, "touch wrong owner should fail\n"); return 1; }
    /* Fresh lease is not reclaimed. */
    frontier_reset_active(db);
    if (frontier_count_state(db, 1) != 1) { fprintf(stderr, "fresh active was reset\n"); return 1; }
    /* Expired lease is reclaimed. */
    sqlite3_exec(h, "UPDATE frontier SET lease_until=1 WHERE url='https://site.test/c'", NULL, NULL, NULL);
    frontier_reset_active(db);
    if (frontier_count_state(db, 0) != 1) { fprintf(stderr, "expired lease not reclaimed\n"); return 1; }

    /* Owner-guarded set_state + attempts (operate on the pending row, which is
       the reclaimed /c). */
    if (frontier_pop_batch(db, &pu, &pd, &pscope, &pvalue, "owner-C", 1) != 1) { fprintf(stderr, "re-pop failed\n"); return 1; }
    if (frontier_set_state(db, pu, 3, "boom", "owner-C") != 1) { fprintf(stderr, "set_state owner failed\n"); return 1; }
    if (frontier_attempts(db, pu) != 1) { fprintf(stderr, "attempts != 1\n"); return 1; }
    /* Wrong owner cannot transition (row already released by owner-C). */
    if (frontier_set_state(db, pu, 2, NULL, "owner-X") != 0) { fprintf(stderr, "wrong-owner set_state should fail\n"); return 1; }

    /* Clean shutdown returns owned rows to pending. */
    frontier_enqueue_scoped(db, "https://site.test/e", 0, 1.0, "host", "site.test");
    frontier_pop_batch(db, &pu, &pd, &pscope, &pvalue, "owner-D", 1);
    frontier_release_owned(db, "owner-D");
    if (count(h, "SELECT COUNT(*) FROM frontier WHERE url='https://site.test/e' AND state=0 AND owner IS NULL") != 1) { fprintf(stderr, "release_owned failed\n"); return 1; }

    /* Interrupted run recovery. */
    sqlite3_exec(h, "INSERT INTO crawl_run(seed,started_at,status) VALUES('old',0,'running')", NULL, NULL, NULL);
    crawl_run_mark_interrupted(db);
    if (count(h, "SELECT COUNT(*) FROM crawl_run WHERE status='interrupted'") < 1) { fprintf(stderr, "run not marked interrupted\n"); return 1; }

    db_close(db);

    /* Byte budget: a tiny budget stops after the first page. */
    const char *path2 = "msearch_test_frontier2.db";
    unlink(path2);
    snprintf(envbuf, sizeof envbuf, "MSEARCH_MEMORY=%s", path2);
    putenv(envbuf);
    crawl_cfg_t cfg2;
    memset(&cfg2, 0, sizeof cfg2);
    cfg2.max_depth = 1; cfg2.max_pages = 10; cfg2.workers = 1; cfg2.delay_ms = 0;
    cfg2.scope = "host"; cfg2.max_bytes = 1;
    if (crawl_site_ex("https://site.test/", &cfg2, NULL, NULL, NULL) != 0) { fprintf(stderr, "crawl2 rc\n"); return 1; }
    ms_db_t *db2 = NULL;
    if (db_corpus_open_rw(path2, &db2) != 0) { fprintf(stderr, "open2 failed\n"); return 1; }
    long pages2 = count(db_handle(db2), "SELECT COUNT(*) FROM page");
    if (pages2 != 1) { fprintf(stderr, "budget pages2 != 1 (got %ld)\n", pages2); return 1; }
    if (count(db_handle(db2), "SELECT COUNT(*) FROM crawl_run WHERE status='budget_exhausted'") < 1) { fprintf(stderr, "status not budget_exhausted\n"); return 1; }
    db_close(db2);
    unlink(path2);

    fetch_set_ops(NULL);
    unlink(path);
    printf("test_frontier: ok\n");
    return 0;
}