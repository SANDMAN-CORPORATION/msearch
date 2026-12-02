#include "db.h"
#include "collections.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fails++; } } while (0)

int main(void) {
    const char *p = "msearch_test_collections.db";
    remove(p);
    if (db_memory_init(p) != 0) { printf("init fail\n"); return 1; }
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(p, &db) != 0) { printf("open fail\n"); return 1; }
    sqlite3 *h = db_handle(db);
    db_migrate(h);

    char cur[256], v[64];
    CK(collection_current(h, cur, sizeof cur) == 0 && strcmp(cur, "default") == 0, "default active");
    CK(collection_create(h, "ds") > 0, "create ds");
    CK(collection_create(h, "ds") == 0, "create ds again -> 0");
    CK(collection_use(h, "ds") == 0, "use ds");
    CK(collection_current(h, cur, sizeof cur) == 0 && strcmp(cur, "ds") == 0, "current ds");
    CK(collection_label(h, 1, "ds") == 1, "label page 1 into ds");
    CK(collection_label(h, 1, "ds") == 0, "label again -> 0");
    CK(collection_unlabel(h, 1, "ds") == 1, "unlabel page 1");
    CK(collection_rename(h, "ds", "data") == 0, "rename ds->data");
    CK(collection_use(h, "data") == 0, "use data");
    CK(meta_get(h, "active_collection", v, sizeof v) == 0 && strcmp(v, "data") == 0, "meta active=data");
    CK(meta_set(h, "k", "v") == 0 && meta_get(h, "k", v, sizeof v) == 0 && strcmp(v, "v") == 0, "meta set/get");
    collection_stats(h, "data", stdout);
    collections_list(h, stdout);
    CK(collection_delete(h, "data") == 0, "delete data");

    db_close(db);
    remove(p);
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_collections: ok\n");
    return 0;
}