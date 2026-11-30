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
        { make_result(out, url, "text/html", "<html><head><title>A</title></head><body>alpha content here</body></html>"); return 0; }
    if (strcmp(url, "https://site.test/b") == 0)
        { make_result(out, url, "text/html", "<html><head><title>B</title></head><body>beta content here</body></html>"); return 0; }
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
    /* External host must not be in the frontier. */
    long ext = count(h, "SELECT COUNT(*) FROM frontier WHERE url LIKE '%other.test%'");
    if (ext != 0) { fprintf(stderr, "external url leaked into frontier\n"); return 1; }
    /* Passage text stored for /a. */
    long pa = count(h, "SELECT COUNT(*) FROM passage p JOIN page pg ON pg.id=p.page_id "
                       "JOIN link l ON l.id=pg.link_id WHERE l.canonical_url='https://site.test/a'");
    if (pa < 1) { fprintf(stderr, "no passage for /a\n"); return 1; }

    db_close(db);
    fetch_set_ops(NULL);
    unlink(path);
    printf("test_frontier: ok\n");
    return 0;
}