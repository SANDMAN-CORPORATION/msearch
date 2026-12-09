#include "db.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int table_exists(sqlite3 *h, const char *name) {
    sqlite3_stmt *st = NULL;
    int found = 0;
    if (sqlite3_prepare_v2(h, "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?",
                           -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, name, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) found = 1;
        sqlite3_finalize(st);
    }
    return found;
}

static int col_exists(sqlite3 *h, const char *table, const char *col) {
    char sql[128];
    snprintf(sql, sizeof sql, "PRAGMA table_info(%s)", table);
    sqlite3_stmt *st = NULL;
    int found = 0;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char *n = (const char *)sqlite3_column_text(st, 1);
            if (n && strcmp(n, col) == 0) { found = 1; break; }
        }
        sqlite3_finalize(st);
    }
    return found;
}

static long schema_version(sqlite3 *h) {
    sqlite3_stmt *st = NULL;
    long v = -1;
    if (sqlite3_prepare_v2(h, "SELECT value FROM meta WHERE key='schema_version'",
                           -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) v = atol((const char *)sqlite3_column_text(st, 0));
        sqlite3_finalize(st);
    }
    return v;
}

int main(void) {
    const char *path = "msearch_test_migrate.db";
    unlink(path);

    if (db_memory_init(path) != 0) { fprintf(stderr, "init failed\n"); return 1; }

    sqlite3 *h = NULL;
    if (sqlite3_open(path, &h) != SQLITE_OK) { fprintf(stderr, "open failed\n"); return 1; }

    if (schema_version(h) != 11) { fprintf(stderr, "schema_version != 11 (got %ld)\n", schema_version(h)); return 1; }
    /* v5 tables. */
    if (!table_exists(h, "frontier")) { fprintf(stderr, "no frontier\n"); return 1; }
    if (!table_exists(h, "crawl_host_state")) { fprintf(stderr, "no crawl_host_state\n"); return 1; }
    if (!table_exists(h, "crawl_run")) { fprintf(stderr, "no crawl_run\n"); return 1; }
    if (!table_exists(h, "robots_cache")) { fprintf(stderr, "no robots_cache\n"); return 1; }
    if (!table_exists(h, "edge")) { fprintf(stderr, "no edge\n"); return 1; }
    /* v11 evidence tables. */
    if (!table_exists(h, "page_snapshot")) { fprintf(stderr, "no page_snapshot\n"); return 1; }
    if (!table_exists(h, "claim")) { fprintf(stderr, "no claim\n"); return 1; }
    if (!table_exists(h, "evidence")) { fprintf(stderr, "no evidence\n"); return 1; }
    if (!table_exists(h, "source_citation")) { fprintf(stderr, "no source_citation\n"); return 1; }
    if (!table_exists(h, "host_lease")) { fprintf(stderr, "no host_lease\n"); return 1; }
    if (!table_exists(h, "job")) { fprintf(stderr, "no job\n"); return 1; }
    /* base columns. */
    if (!col_exists(h, "page", "raw_body")) { fprintf(stderr, "no page.raw_body\n"); return 1; }
    if (!col_exists(h, "page", "parse_status")) { fprintf(stderr, "no page.parse_status\n"); return 1; }
    if (!col_exists(h, "page", "parse_note")) { fprintf(stderr, "no page.parse_note\n"); return 1; }
    /* v9. */
    if (!col_exists(h, "passage", "boilerplate")) { fprintf(stderr, "no passage.boilerplate\n"); return 1; }
    if (!col_exists(h, "frontier", "scope")) { fprintf(stderr, "no frontier.scope\n"); return 1; }
    if (!col_exists(h, "frontier", "scope_value")) { fprintf(stderr, "no frontier.scope_value\n"); return 1; }
    /* v10. */
    if (!col_exists(h, "frontier", "owner")) { fprintf(stderr, "no frontier.owner\n"); return 1; }
    if (!col_exists(h, "frontier", "lease_until")) { fprintf(stderr, "no frontier.lease_until\n"); return 1; }
    if (!col_exists(h, "crawl_run", "worker_id")) { fprintf(stderr, "no crawl_run.worker_id\n"); return 1; }
    /* v11 source lineage. */
    if (!col_exists(h, "source", "publisher")) { fprintf(stderr, "no source.publisher\n"); return 1; }
    if (!col_exists(h, "source", "ownership_group")) { fprintf(stderr, "no source.ownership_group\n"); return 1; }
    if (!col_exists(h, "source", "original_url")) { fprintf(stderr, "no source.original_url\n"); return 1; }
    /* (claim has no status column by design: classification lives in the
       evidence table's relation, evaluated by evidence_evaluate.) */

    /* Simulate a v4 DB: drop a v5 table and reset the version, then migrate again. */
    sqlite3_exec(h, "DROP TABLE edge; UPDATE meta SET value='4' WHERE key='schema_version';", NULL, NULL, NULL);
    sqlite3_close(h);

    ms_db_t *db = NULL;
    if (db_corpus_open_rw(path, &db) != 0) { fprintf(stderr, "open_rw failed\n"); return 1; }
    sqlite3 *h2 = db_handle(db);
    if (schema_version(h2) != 11) { fprintf(stderr, "re-migrate version != 11\n"); return 1; }
    if (!table_exists(h2, "edge")) { fprintf(stderr, "edge not recreated\n"); return 1; }
    /* Idempotent second call. */
    if (db_migrate(h2) != 0) { fprintf(stderr, "second migrate failed\n"); return 1; }
    if (schema_version(h2) != 11) { fprintf(stderr, "version drifted\n"); return 1; }

    /* Frontier helpers with scope + owner. */
    const char *owner = "test-owner";
    if (frontier_enqueue_scoped(db, "https://a.test/x", 0, 1.0, "host", "a.test") != 1) { fprintf(stderr, "enqueue new != 1\n"); return 1; }
    if (frontier_enqueue_scoped(db, "https://a.test/x", 0, 1.0, "host", "a.test") != 0) { fprintf(stderr, "enqueue dup != 0\n"); return 1; }
    frontier_enqueue_scoped(db, "https://a.test/y", 1, 0.5, "external", "");
    char urls[8][1024]; int depths[8];
    char scopes[8][16]; char values[8][256];
    int n = frontier_pop_batch(db, urls, depths, scopes, values, owner, 8);
    if (n != 2) { fprintf(stderr, "pop != 2 (got %d)\n", n); return 1; }
    if (scopes[0][0] == '\0') { fprintf(stderr, "scope not copied\n"); return 1; }
    if (frontier_count_state(db, 1) != 2) { fprintf(stderr, "active count != 2\n"); return 1; }
    /* Owner-guarded set_state: correct owner succeeds. */
    if (frontier_set_state(db, urls[0], 2, NULL, owner) != 1) { fprintf(stderr, "set_state (owner) != 1\n"); return 1; }
    if (frontier_count_state(db, 2) != 1) { fprintf(stderr, "done count != 1\n"); return 1; }
    /* Wrong owner is refused. */
    if (frontier_set_state(db, urls[1], 2, NULL, "other-owner") != 0) { fprintf(stderr, "set_state (wrong owner) != 0\n"); return 1; }
    if (frontier_reset_active(db) != 0) { fprintf(stderr, "reset_active (fresh leases) != 0\n"); return 1; }

    /* Edge + inbound. */
    if (edge_add(db, "https://a.test/x", "https://a.test/y") != 1) { fprintf(stderr, "edge new != 1\n"); return 1; }
    if (edge_add(db, "https://a.test/x", "https://a.test/y") != 0) { fprintf(stderr, "edge dup != 0\n"); return 1; }

    /* Host state upsert. */
    if (host_state_set(db, "a.test", 1000, 123, 0) != 0) { fprintf(stderr, "host set failed\n"); return 1; }
    int d = 0, infl = -1; long long lr = 0;
    if (host_state_get(db, "a.test", &d, &lr, &infl) != 0 || d != 1000 || lr != 123) { fprintf(stderr, "host get mismatch\n"); return 1; }
    if (host_state_set(db, "a.test", 2000, 456, 1) != 0) { fprintf(stderr, "host update failed\n"); return 1; }
    if (host_state_get(db, "a.test", &d, &lr, &infl) != 0 || d != 2000 || infl != 1) { fprintf(stderr, "host update mismatch\n"); return 1; }

    /* Robots cache. */
    if (robots_cache_put(db, "a.test", "User-agent: *\nDisallow: /private") != 0) { fprintf(stderr, "robots put failed\n"); return 1; }
    char rb[512]; long long ts = 0;
    if (robots_cache_get(db, "a.test", rb, sizeof rb, &ts) != 1 || strstr(rb, "Disallow") == NULL) { fprintf(stderr, "robots get failed\n"); return 1; }

    /* Crawl run. */
    long long run_id = 0;
    if (crawl_run_start(db, "https://a.test/x", &run_id) != 0 || run_id <= 0) { fprintf(stderr, "run start failed\n"); return 1; }
    if (crawl_run_finish(db, run_id, 2, 2, "done") != 0) { fprintf(stderr, "run finish failed\n"); return 1; }

    /* host_lease round-trip. */
    /* (schema presence already checked above) */

    db_close(db);
    sqlite3_close(h2);
    unlink(path);
    printf("test_migrate: ok\n");
    return 0;
}
