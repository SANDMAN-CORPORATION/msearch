#include "db.h"
#include "dedup.h"
#include "collections.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

static long qcount(sqlite3 *h, const char *sql) {
    sqlite3_stmt *st = NULL;
    long c = -1;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) c = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    return c;
}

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
    /* Mirror the crawl flow (crawl.c): label into the collection, then record
       the dedup sketches. dedup_check is collection-scoped. */
    collection_label(h, pid, "default");
    dedup_record(h, pid, "wasi component model example passage");
    CK(dedup_check(h, "wasi component model example passage", "example.com", "default") == 1, "near-dup detected");
    CK(dedup_check(h, "completely different topic entirely", "example.com", "default") == 0, "new content kept");

    /* Short docs (1-4 tokens) must get distinct MinHash signatures. */
    unsigned int *s1 = NULL, *s2 = NULL;
    int n1 = minhash_signature("alpha beta gamma", &s1, 64);
    int n2 = minhash_signature("delta epsilon zeta", &s2, 64);
    CK(n1 == 64 && n2 == 64, "short sig length");
    CK(n1 > 0 && n2 > 0 && memcmp(s1, s2, (size_t)n1 * sizeof(unsigned int)) != 0,
       "unrelated short docs differ");
    free(s1); free(s2);

    /* Boilerplate is flagged (boilerplate=1), never deleted. */
    const char *shared = "this is a repeated boilerplate passage shared across pages";
    long long bpids[3];
    for (int i = 0; i < 3; i++) {
        corpus_page_t bp; memset(&bp, 0, sizeof bp);
        char url[64]; snprintf(url, sizeof url, "https://boiler.test/%d", i);
        bp.canonical_url = url; bp.final_url = url; bp.title = "B";
        bp.status_code = 200; bp.content_type = "text/html";
        bp.bytes = 10; bp.content_hash = "h"; bp.host = "boiler.test"; bp.path_key = "p";
        const char *bps[] = { shared };
        bp.passages = bps; bp.passage_count = 1;
        CK(db_acquire_page(db, &bp, &bpids[i]) == 0, "boilerplate acquire");
        collection_label(h, bpids[i], "default");
    }
    dedup_strip_boilerplate(h, bpids[2], "boiler.test", "default");
    long still = qcount(h, "SELECT COUNT(*) FROM passage p JOIN page pg ON pg.id=p.page_id "
                           "JOIN link l ON l.id=pg.link_id "
                           "WHERE l.canonical_url='https://boiler.test/2'");
    CK(still == 1, "boilerplate passage retained (not deleted)");
    long flagged = qcount(h, "SELECT COUNT(*) FROM passage p JOIN page pg ON pg.id=p.page_id "
                             "JOIN link l ON l.id=pg.link_id "
                             "WHERE l.canonical_url='https://boiler.test/2' AND p.boilerplate=1");
    CK(flagged == 1, "boilerplate passage flagged");

    db_close(db);
    remove(p);
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_dedup: ok\n");
    return 0;
}