#include "db.h"
#include "query.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(void) {
    const char *p = "msearch_test_profile.db";
    remove(p);
    if (db_memory_init(p) != 0) { printf("init fail\n"); return 1; }
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(p, &db) != 0) { printf("open fail\n"); return 1; }
    sqlite3 *h = db_handle(db);
    db_migrate(h);

    CK(cmd_profile(h, NULL, stdout) == 0, "profile whole corpus");
    CK(cmd_profile(h, "default", stdout) == 0, "profile default collection");
    CK(cmd_stats(h, stdout) == 0, "stats");
    CK(cmd_graph(h, stdout) == 0, "graph");

    db_close(db);
    remove(p);
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_profile: ok\n");
    return 0;
}