#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sqlite3.h>
#include "db.h"

static int fails = 0;
#define CK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL: %s\n", m); fails++; } } while (0)

static long long query_int(const char *path, const char *sql) {
    sqlite3 *h = NULL;
    if (sqlite3_open_v2(path, &h, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, NULL)
        != SQLITE_OK) { if (h) sqlite3_close(h); return -1; }
    sqlite3_stmt *st = NULL;
    long long v = -1;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) v = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    sqlite3_close(h);
    return v;
}

int main(void) {
    char tmpl[] = "msearch_test_db_XXXXXX";
    char *dir = mkdtemp(tmpl);
    CK(dir != NULL, "mkdtemp");
    if (!dir) return 1;

    char path[1024];
    snprintf(path, sizeof path, "%s/memory.db", dir);

    /* 1. Init creates schema version 11. */
    CK(db_memory_init(path) == 0, "memory_init");
    CK(query_int(path, "SELECT COUNT(*) FROM meta WHERE key='schema_version'") == 1,
       "meta row exists");
    CK(query_int(path, "SELECT CAST(value AS INTEGER) FROM meta WHERE key='schema_version'") == 11,
       "schema_version is 11");
    CK(query_int(path, "SELECT COUNT(*) FROM sqlite_master WHERE name='passage_fts'") == 1,
       "passage_fts table exists");

    /* 2. Session attaches read-only. */
    ms_db_t *db = NULL;
    int mem_ok = 0;
    CK(db_session_open(&db, path, &mem_ok) == 0, "session open");
    CK(mem_ok == 1, "memory attached");
    CK(db_memory_attached(db) == 1, "db_memory_attached");

    /* 3. Session writes work. */
    int64_t turn_id = 0, query_id = 0, result_id = 0;
    CK(db_insert_turn(db, 1, "user", "hello", &turn_id) == 0, "insert turn");
    CK(db_insert_query(db, turn_id, "base", "hello world", &query_id) == 0, "insert query");
    CK(db_insert_search_result(db, query_id, "stub", 1, 0,
                               "https://example.test/x", "t", "s", 0, 0.5,
                               &result_id) == 0, "insert result");

    /* 4. Lookup against empty memory returns not-found. */
    int64_t link = -1;
    CK(db_lookup_link(db, "https://example.test/x", &link) == 1, "lookup miss");

    db_close(db);

    /* 5. Memory was not mutated by the session. */
    CK(query_int(path, "SELECT COUNT(*) FROM domain") == 0, "domain empty");
    CK(query_int(path, "SELECT COUNT(*) FROM source") == 0, "source empty");
    CK(query_int(path, "SELECT COUNT(*) FROM link")   == 0, "link empty");

    /* 6. Reopen read-only succeeds. */
    sqlite3 *h = NULL;
    CK(sqlite3_open_v2(path, &h, SQLITE_OPEN_READONLY | SQLITE_OPEN_URI, NULL) == SQLITE_OK,
       "reopen ro");
    if (h) sqlite3_close(h);

    /* Cleanup */
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "rm -f %s/memory.db; rmdir %s", dir, dir);
    if (system(cmd) != 0) { /* best effort */ }

    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    printf("db tests passed\n");
    return 0;
}