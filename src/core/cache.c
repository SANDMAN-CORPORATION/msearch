#include "cache.h"
#include "db.h"
#include "ms_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

#define TTL 86400 /* 24h */

static void normalize(const char *in, char *out, size_t outsz) {
    size_t j = 0; int sp = 0;
    for (const char *p = in; *p && j + 1 < outsz; p++) {
        unsigned char c = (unsigned char)*p;
        if (c==' '||c=='\t'||c=='\n'||c=='\r') { sp = 1; continue; }
        if (sp && j > 0) out[j++] = ' ';
        sp = 0;
        out[j++] = (char)tolower(c);
    }
    out[j] = 0;
}

static const char *corpus_path(void) {
    const char *p = getenv("MSEARCH_MEMORY");
    return (p && p[0]) ? p : "memory.db";
}

static const char *sp(sqlite3 *h) {
    sqlite3_stmt *st = NULL;
    static char buf[8]; buf[0] = 0;
    if (sqlite3_prepare_v2(h, "SELECT 1 FROM mem.link LIMIT 1", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) snprintf(buf, sizeof buf, "mem.");
        sqlite3_finalize(st);
    }
    return buf;
}

int cache_get(sqlite3 *h, const char *provider, const char *query, char *out, size_t outsz) {
    out[0] = 0;
    if (!h || !provider || !query) return 0;
    const char *p = sp(h);
    char sql[256]; snprintf(sql, sizeof sql,
        "SELECT results_json FROM %scache WHERE provider=? AND query=? AND ts > ?", p);
    char nq[1024]; normalize(query, nq, sizeof nq);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, provider, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, nq, -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 3, (long long)time(NULL) - TTL);
    int ok = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        const char *rj = (const char *)sqlite3_column_text(st, 0);
        if (rj) { snprintf(out, outsz, "%s", rj); ok = 1; }
    }
    sqlite3_finalize(st);
    return ok;
}

int cache_put(const char *provider, const char *query, const char *results_json) {
    if (!provider || !query || !results_json) return -1;
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(corpus_path(), &db) != 0) return -1;
    sqlite3 *h = db_handle(db);
    char nq[1024]; normalize(query, nq, sizeof nq);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h,
        "INSERT OR REPLACE INTO cache(provider,query,results_json,ts) VALUES(?,?,?,?)",
        -1, &st, NULL) != SQLITE_OK) { db_close(db); return -1; }
    sqlite3_bind_text(st, 1, provider, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, nq, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 3, results_json, -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 4, (long long)time(NULL));
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    db_close(db);
    return rc == SQLITE_DONE ? 0 : -1;
}

void cache_clear(void) {
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(corpus_path(), &db) != 0) return;
    sqlite3 *h = db_handle(db);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, "DELETE FROM cache", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_step(st); sqlite3_finalize(st);
    }
    db_close(db);
}