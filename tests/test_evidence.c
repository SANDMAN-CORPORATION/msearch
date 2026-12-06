#include "db.h"
#include "evidence.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

static long q(sqlite3 *h, const char *sql) {
    sqlite3_stmt *st = NULL;
    long c = -1;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) c = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    return c;
}

static long long add_page(ms_db_t *db, const char *url, const char *host,
                          const char *passage, const char *og) {
    corpus_page_t pg;
    memset(&pg, 0, sizeof pg);
    pg.canonical_url = url; pg.final_url = url; pg.title = "T";
    pg.status_code = 200; pg.content_type = "text/html";
    pg.bytes = 100; pg.content_hash = "h"; pg.host = host; pg.path_key = "p";
    const char *ps[] = { passage };
    pg.passages = ps; pg.passage_count = 1;
    int64_t pid = 0;
    if (db_acquire_page(db, &pg, &pid) != 0) return 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db_handle(db),
        "UPDATE source SET ownership_group=? WHERE id=(SELECT source_id FROM link WHERE canonical_url=?)",
        -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, og, -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 2, url, -1, SQLITE_STATIC);
        sqlite3_step(st);
        sqlite3_finalize(st);
    }
    return pid;
}

int main(void) {
    const char *p = "msearch_test_evidence.db";
    remove(p);
    if (db_memory_init(p) != 0) { printf("init fail\n"); return 1; }
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(p, &db) != 0) { printf("open fail\n"); return 1; }
    sqlite3 *h = db_handle(db);

    const char *sentence = "the sky is blue today and it is clear";
    long long a = add_page(db, "https://a.test/x", "a.test", sentence, "acme");
    long long b = add_page(db, "https://b.test/x", "b.test", sentence, "acme");
    long long c = add_page(db, "https://c.test/x", "c.test", sentence, "independent");
    CK(a > 0 && b > 0 && c > 0, "pages acquired");

    CK(page_snapshot_insert(h, a, "hash", 1, NULL) > 0, "snapshot insert");
    CK(q(h, "SELECT COUNT(*) FROM page_snapshot") == 1, "snapshot row");

    claims_extract_for_page(h, a);
    claims_extract_for_page(h, b);
    claims_extract_for_page(h, c);
    CK(q(h, "SELECT COUNT(*) FROM claim") >= 3, "claims extracted");
    long before = q(h, "SELECT COUNT(*) FROM claim");
    claims_extract_for_page(h, a);
    CK(q(h, "SELECT COUNT(*) FROM claim") == before, "idempotent extract");

    evidence_result_t ev;
    CK(evidence_evaluate(h, "sky blue", NULL, 0, &ev) == 0, "evaluate ok");
    CK(ev.independent_groups == 2, "two independent groups (acme + independent)");
    CK(ev.n_support >= 3, "at least three supporting claims");
    CK(ev.sufficient == 1, "sufficient");
    CK(ev.contradictory == 0, "not contradictory");

    evidence_claim_t extra[4];
    int ne = claims_extract_inmemory((const char *[]){ "the sky is not blue today at all" }, 1, extra, 4);
    CK(ne == 1, "transient claim");
    evidence_result_t ev2;
    evidence_evaluate(h, "sky blue", extra, ne, &ev2);
    CK(ev2.contradictory == 1, "contradiction detected");
    CK(ev2.sufficient == 0, "not sufficient when contradicted");

    db_close(db);
    remove(p);
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_evidence: ok\n");
    return 0;
}