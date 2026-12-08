#include "db.h"
#include "evidence.h"
#include "fixtures/evidence/labelled_cases.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Fixed timestamp keeps fixtures deterministic across runs. */
#define LAB_NOW 1735689600LL

static sqlite3 *g_h = NULL;

static int exec_sql(const char *sql) {
    char *err = NULL;
    int rc = sqlite3_exec(g_h, sql, NULL, NULL, &err);
    if (err) sqlite3_free(err);
    return rc;
}

/* Plain INSERT is sufficient: each case runs in a fresh corpus and every
   (host, url) pair within a case is unique, so no duplicates arise. */
static long long add_domain(const char *host) {
    sqlite3_stmt *st = NULL;
    long long id = -1;
    if (sqlite3_prepare_v2(g_h,
            "INSERT INTO domain(host,first_seen,last_seen) VALUES(?,?,?)",
            -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, host, -1, SQLITE_STATIC);
        sqlite3_bind_int64(st, 2, LAB_NOW);
        sqlite3_bind_int64(st, 3, LAB_NOW);
        if (sqlite3_step(st) == SQLITE_DONE) id = sqlite3_last_insert_rowid(g_h);
        sqlite3_finalize(st);
    }
    return id;
}

static long long add_source(long long domain_id, const char *ownership_group) {
    sqlite3_stmt *st = NULL;
    long long id = -1;
    if (sqlite3_prepare_v2(g_h,
        "INSERT INTO source(domain_id,path_key,primary_url,title,origin,"
        "authority,authority_source,preferred,blocked,recrawl,created_at,"
        "last_seen,ownership_group) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)",
        -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, domain_id);
        sqlite3_bind_text(st, 2, "k", -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 3, "u", -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 4, "t", -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 5, "unknown", -1, SQLITE_STATIC);
        sqlite3_bind_double(st, 6, 0.5);
        sqlite3_bind_text(st, 7, "computed", -1, SQLITE_STATIC);
        sqlite3_bind_int(st, 8, 0);
        sqlite3_bind_int(st, 9, 0);
        sqlite3_bind_int(st, 10, 0);
        sqlite3_bind_int64(st, 11, LAB_NOW);
        sqlite3_bind_int64(st, 12, LAB_NOW);
        sqlite3_bind_text(st, 13, ownership_group ? ownership_group : "",
                          -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_DONE) id = sqlite3_last_insert_rowid(g_h);
        sqlite3_finalize(st);
    }
    return id;
}

static long long add_link(long long source_id, const char *canonical_url) {
    sqlite3_stmt *st = NULL;
    long long id = -1;
    if (sqlite3_prepare_v2(g_h,
            "INSERT INTO link(source_id,canonical_url,first_seen,last_seen) "
            "VALUES(?,?,?,?)", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, source_id);
        sqlite3_bind_text(st, 2, canonical_url, -1, SQLITE_STATIC);
        sqlite3_bind_int64(st, 3, LAB_NOW);
        sqlite3_bind_int64(st, 4, LAB_NOW);
        if (sqlite3_step(st) == SQLITE_DONE) id = sqlite3_last_insert_rowid(g_h);
        sqlite3_finalize(st);
    }
    return id;
}

static long long add_page(long long link_id, const char *final_url,
                          const char *content_hash) {
    sqlite3_stmt *st = NULL;
    long long id = -1;
    if (sqlite3_prepare_v2(g_h,
        "INSERT INTO page(link_id,final_url,title,status_code,content_type,"
        "bytes,content_hash,extraction_version,discovered_via,fetched_at) "
        "VALUES(?,?,?,?,?,?,?,?,?,?)", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, link_id);
        sqlite3_bind_text(st, 2, final_url, -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 3, "T", -1, SQLITE_STATIC);
        sqlite3_bind_int(st, 4, 200);
        sqlite3_bind_text(st, 5, "text/html", -1, SQLITE_STATIC);
        sqlite3_bind_int64(st, 6, 100);
        sqlite3_bind_text(st, 7, content_hash, -1, SQLITE_STATIC);
        sqlite3_bind_int(st, 8, 1);
        sqlite3_bind_text(st, 9, "manual", -1, SQLITE_STATIC);
        sqlite3_bind_int64(st, 10, LAB_NOW);
        if (sqlite3_step(st) == SQLITE_DONE) id = sqlite3_last_insert_rowid(g_h);
        sqlite3_finalize(st);
    }
    return id;
}

static int add_passage(long long page_id, const char *text,
                       const char *content_hash) {
    sqlite3_stmt *st = NULL;
    int rc = -1;
    if (sqlite3_prepare_v2(g_h,
            "INSERT INTO passage(page_id,ordinal,text,text_hash) VALUES(?,1,?,?)",
            -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, page_id);
        sqlite3_bind_text(st, 2, text, -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 3, content_hash, -1, SQLITE_STATIC);
        rc = (sqlite3_step(st) == SQLITE_DONE) ? 0 : -1;
        sqlite3_finalize(st);
    }
    return rc;
}

static int add_snapshot(long long page_id, const char *content_hash) {
    sqlite3_stmt *st = NULL;
    int rc = -1;
    if (sqlite3_prepare_v2(g_h,
        "INSERT INTO page_snapshot(page_id,fetched_at,content_hash,"
        "extraction_version,note) VALUES(?,?,?,1,'lab')", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, page_id);
        sqlite3_bind_int64(st, 2, LAB_NOW);
        sqlite3_bind_text(st, 3, content_hash, -1, SQLITE_STATIC);
        rc = (sqlite3_step(st) == SQLITE_DONE) ? 0 : -1;
        sqlite3_finalize(st);
    }
    return rc;
}

/* Materialise one labelled document into the corpus: domain, source, link,
   page, passage, then extract its claim(s) via the real claims extractor, and
   finally record a page snapshot. */
static int add_doc(const lab_doc_t *d) {
    char hash[17];
    long long domain_id, source_id, link_id, page_id;
    domain_id = add_domain(d->host);
    if (domain_id < 0) return -1;
    source_id = add_source(domain_id, d->ownership_group);
    if (source_id < 0) return -1;
    link_id = add_link(source_id, d->url);
    if (link_id < 0) return -1;
    claim_fingerprint(d->passage, hash);
    page_id = add_page(link_id, d->url, hash);
    if (page_id < 0) return -1;
    if (add_passage(page_id, d->passage, hash) != 0) return -1;
    /* claims_extract_for_page reads the passage table and writes claim rows. */
    if (claims_extract_for_page(g_h, page_id) < 0) return -1;
    if (add_snapshot(page_id, hash) != 0) return -1;
    return 0;
}

int main(void) {
    int fails = 0;
    long tp = 0, fp = 0, fn = 0, tn = 0;

    printf("== evidence labelled precision/recall harness (R4 / F-13) ==\n");

    for (int i = 0; i < lab_n_cases; i++) {
        const lab_case_t *c = &lab_cases[i];
        char path[64];
        snprintf(path, sizeof path, "msearch_lab_%d.db", i);
        remove(path);

        ms_db_t *db = NULL;
        if (db_memory_init(path) != 0) {
            printf("FAIL %s: db_memory_init\n", c->name);
            fails++;
            continue;
        }
        if (db_corpus_open_rw(path, &db) != 0) {
            printf("FAIL %s: db_corpus_open_rw\n", c->name);
            fails++;
            continue;
        }
        g_h = db_handle(db);

        for (int d = 0; d < c->ndocs && c->docs[d].passage != NULL; d++) {
            if (add_doc(&c->docs[d]) != 0) {
                printf("FAIL %s: add_doc %d\n", c->name, d);
                fails++;
            }
        }

        evidence_result_t ev;
        memset(&ev, 0, sizeof ev);
        int rc = evidence_evaluate(g_h, c->query, NULL, 0, &ev);

        int ok = (rc == 0) &&
                 (ev.n_support == c->exp_support) &&
                 (ev.n_contradict == c->exp_contradict) &&
                 (ev.n_unclassified == c->exp_unclassified) &&
                 (ev.independent_groups == c->exp_independent_groups) &&
                 (ev.sufficient == c->exp_sufficient);

        if (!ok) {
            printf("FAIL %s: rc=%d support=%d(exp %d) contradict=%d(exp %d) "
                   "unclassified=%d(exp %d) groups=%d(exp %d) sufficient=%d(exp %d)\n",
                   c->name, rc, ev.n_support, c->exp_support,
                   ev.n_contradict, c->exp_contradict,
                   ev.n_unclassified, c->exp_unclassified,
                   ev.independent_groups, c->exp_independent_groups,
                   ev.sufficient, c->exp_sufficient);
            fails++;
        } else {
            printf("ok   %s: support=%d contradict=%d unclassified=%d "
                   "groups=%d sufficient=%d\n",
                   c->name, ev.n_support, ev.n_contradict,
                   ev.n_unclassified, ev.independent_groups, ev.sufficient);
        }

        /* Precision/recall measured against semantic ground truth. */
        if (c->gt_sufficient && ev.sufficient) tp++;
        else if (!c->gt_sufficient && ev.sufficient) fp++;
        else if (c->gt_sufficient && !ev.sufficient) fn++;
        else tn++;

        /* Hard rule (F-13): a false positive must never become an answered
           (sufficient) result. */
        if (!c->gt_sufficient && ev.sufficient) {
            printf("HARD-RULE VIOLATION %s: sufficient with no ground truth\n",
                   c->name);
            fails++;
        }

        db_close(db);
        remove(path);
    }

    double precision = (tp + fp) ? (double)tp / (double)(tp + fp) : 0.0;
    double recall = (tp + fn) ? (double)tp / (double)(tp + fn) : 0.0;

    printf("\n== results: TP=%ld FP=%ld FN=%ld TN=%ld "
           "precision=%.2f%% recall=%.2f%% false_positives=%ld ==\n",
           tp, fp, fn, tn, precision * 100.0, recall * 100.0, fp);

    if (fp > 0) {
        printf("FAIL: false positives detected\n");
        fails++;
    }

    if (fails) {
        printf("%d failures\n", fails);
        return 1;
    }
    printf("test_evidence_lab: ok\n");
    return 0;
}
