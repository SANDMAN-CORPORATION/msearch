#include "db.h"
#include "dedup.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(void) {
    const char *p = "msearch_test_dedup.db";
    remove(p);
    if (db_memory_init(p) != 0) { printf("init fail\n"); return 1; }
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(p, &db) != 0) { printf("open fail\n"); return 1; }
    sqlite3 *h = db_handle(db);

    /* MinHash determinism. */
    unsigned int *a = NULL, *b = NULL;
    int na = minhash_signature("wasi component model example", &a, 64);
    int nb = minhash_signature("wasi component model example", &b, 64);
    CK(na == 64 && na == nb, "minhash 64");
    CK(na > 0 && memcmp(a, b, (size_t)na * sizeof(unsigned int)) == 0, "minhash deterministic");
    int buckets[16];
    CK(minhash_bands(a, na, 16, 4, buckets) == 16, "minhash bands");
    free(a); free(b);

    /* Acquire + record + near-dup check. */
    corpus_page_t pg; memset(&pg, 0, sizeof pg);
    pg.canonical_url = "https://example.com/a"; pg.final_url = pg.canonical_url;
    pg.title = "Example"; pg.status_code = 200; pg.content_type = "text/html";
    pg.bytes = 100; pg.content_hash = "abc"; pg.host = "example.com"; pg.path_key = "a";
    const char *ps[] = { "wasi component model example passage" };
    pg.passages = ps; pg.passage_count = 1;
    int64_t pid = 0;
    CK(db_acquire_page(db, &pg, &pid) == 0, "acquire");
    dedup_record(h, pid, "wasi component model example passage");
    CK(dedup_check(h, "wasi component model example passage", "example.com", "default") == 1, "near-dup detected");
    CK(dedup_check(h, "completely different topic entirely", "example.com", "default") == 0, "new content kept");

    db_close(db);
    remove(p);
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_dedup: ok\n");
    return 0;
}