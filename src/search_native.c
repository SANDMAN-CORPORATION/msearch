#include "search_provider.h"
#include "db.h"
#include "url.h"
#include "ms_log.h"
#include <sqlite3.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdio.h>

typedef struct { ms_db_t *db; } native_ctx_t;

/* Return "mem." when the persistent corpus is ATTACHed, else "". The query
   path opens an in-memory session DB and ATTACHes the corpus as "mem", so all
   corpus tables must be schema-qualified or SQLite resolves them against the
   empty session DB ("no such table: page"). */
static const char *sp(sqlite3 *h) {
    static char buf[8];
    buf[0] = 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, "SELECT 1 FROM mem.link LIMIT 1", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) snprintf(buf, sizeof buf, "mem.");
        sqlite3_finalize(st);
    }
    return buf;
}

static void set_err(search_provider_t *p, const char *code,
                    const char *msg, int retryable) {
    p->err_component = "search";
    p->err_code = code;
    p->err_message = msg;
    p->err_retryable = retryable;
}

/* Build FTS5 MATCH from a planner string. Planner guarantees lowercase
   alphanumeric tokens (M0 §11). Terms are joined with AND; up to 8. */
static int build_match(const char *planner_text, char *out, size_t outsz) {
    out[0] = 0;
    if (!planner_text || !planner_text[0]) return 0;
    size_t off = 0;
    const char *p = planner_text;
    int used = 0;
    while (*p && used < 8) {
        while (*p && !isalnum((unsigned char)*p)) p++;
        if (!*p) break;
        const char *s = p;
        while (*p && isalnum((unsigned char)*p)) p++;
        size_t tl = (size_t)(p - s);
        if (tl < 2) continue;
        if (used > 0) {
            if (off + 5 >= outsz) break;
            memcpy(out + off, " AND ", 5);
            off += 5;
        }
        if (off + tl + 1 >= outsz) break;
        memcpy(out + off, s, tl);
        off += tl;
        out[off] = 0;
        used++;
    }
    return 0;
}

static int native_execute(search_provider_t *p, const search_request_t *req,
                          search_sink_fn sink, void *ctx) {
    native_ctx_t *n = p->ctx;
    p->err_component = NULL; p->err_code = NULL;
    p->err_message = NULL;   p->err_retryable = 0;
    p->last_response_bytes = 0;

    if (!n || !n->db) { set_err(p, "internal_error", "no db", 0); return -1; }
    if (!db_memory_attached(n->db) || !db_corpus_tables_present(n->db))
        return 0;   /* empty corpus, zero candidates, status=ranked */

    sqlite3 *h = db_handle(n->db);
    if (!h) { set_err(p, "internal_error", "no db handle", 0); return -1; }

    char match[1024];
    if (build_match(req->text, match, sizeof match) != 0 || !match[0])
        return 0;   /* §1: empty MATCH -> zero candidates, no SQL */

    int filter_active = (req->include_hosts_count > 0 ||
                         req->exclude_hosts_count > 0);
    int fetch_limit = filter_active ? 1000 : 100;

    const char *pre = sp(h);
    /* Active collection (meta.active_collection); default "default". */
    char coll[256] = "default";
    {
        char msql[128];
        snprintf(msql, sizeof msql, "SELECT value FROM %smeta WHERE key='active_collection'", pre);
        sqlite3_stmt *cst = NULL;
        if (sqlite3_prepare_v2(h, msql, -1, &cst, NULL) == SQLITE_OK) {
            if (sqlite3_step(cst) == SQLITE_ROW && sqlite3_column_text(cst, 0))
                snprintf(coll, sizeof coll, "%s", (const char *)sqlite3_column_text(cst, 0));
            sqlite3_finalize(cst);
        }
    }
    char sql[2048];
    /* FTS5 quirk: the table may be schema-qualified in FROM, but MATCH and
       bm25() must use the bare (unqualified) FTS table name.
       Collection + boilerplate scoping happen INSIDE the candidate CTE so the
       LIMIT applies after restriction (not before). */
    snprintf(sql, sizeof sql,
        "WITH cand AS ("
        "  SELECT passage_fts.rowid AS rid "
        "  FROM %spassage_fts "
        "  JOIN %spassage p ON p.id = passage_fts.rowid "
        "  WHERE passage_fts MATCH ? "
        "    AND p.boilerplate = 0 "
        "    AND EXISTS (SELECT 1 FROM %spage_collection pc "
        "      JOIN %scollection c2 ON c2.id = pc.collection_id "
        "      WHERE pc.page_id = p.page_id AND c2.name = ?) "
        "  ORDER BY bm25(passage_fts) ASC, passage_fts.rowid ASC "
        "  LIMIT ?"
        ") "
        "SELECT c.rid, p.id, pg.id, p.text, pg.final_url, pg.title, d.host "
        "FROM cand c "
        "JOIN %spassage p ON p.id = c.rid "
        "JOIN %spage pg ON pg.id = p.page_id "
        "JOIN %slink l ON l.id = pg.link_id "
        "JOIN %ssource s ON s.id = l.source_id "
        "JOIN %sdomain d ON d.id = s.domain_id ",
        pre, pre, pre, pre, pre, pre, pre, pre, pre);

    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) != SQLITE_OK) {
        set_err(p, "internal_error", "prepare failed", 0);
        return -1;
    }
    sqlite3_bind_text(st, 1, match, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, coll, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 3, fetch_limit);

    int rank = 0;
    int rc = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        if (req->cancel && *req->cancel) {
            set_err(p, "cancelled", "cancelled", 0);
            rc = -1;
            break;
        }
        const char *host = (const char *)sqlite3_column_text(st, 6);
        if (!search_host_allowed(host ? host : "",
                                 req->include_hosts, req->include_hosts_count,
                                 req->exclude_hosts, req->exclude_hosts_count))
            continue;

        search_result_t r;
        memset(&r, 0, sizeof r);
        r.url          = (const char *)sqlite3_column_text(st, 4);
        r.title        = (const char *)sqlite3_column_text(st, 5);
        r.snippet      = (const char *)sqlite3_column_text(st, 3);
        r.provider_rank = ++rank;
        r.published_at = 0;
        if (sink(ctx, &r) != 0) { rc = -1; break; }
        if (req->max_results && (size_t)rank >= req->max_results) break;
    }
    sqlite3_finalize(st);
    return rc;
}

static void native_close(search_provider_t *p) {
    if (!p) return;
    free(p->ctx);
    free(p);
}

search_provider_t *search_provider_native(ms_db_t *db) {
    native_ctx_t *c = calloc(1, sizeof *c);
    if (!c) return NULL;
    c->db = db;
    search_provider_t *p = calloc(1, sizeof *p);
    if (!p) { free(c); return NULL; }
    p->name = "native";
    p->execute = native_execute;
    p->close = native_close;
    p->ctx = c;
    return p;
}