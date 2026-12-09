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

/* Stopwords excluded from native FTS AND queries. A natural-language question
   like "who runs sandman corporation" must not become `who AND runs AND
   sandman AND corporation` (requires all four in one passage -> zero hits).
   Only content terms are ANDed; `req->text` still carries the original text
   for display/external providers. */
static const char *NATIVE_STOP[] = {
    "a","an","the","of","to","in","on","at","for","and","or","is","are",
    "was","were","be","been","being","by","with","from","as","that","this",
    "these","those","it","its","what","who","when","where","why","how",
    "which","do","does","did","can","could","would","should","will",
    NULL
};

static int is_stop_len(const char *s, size_t len) {
    for (int i = 0; NATIVE_STOP[i]; i++)
        if (strlen(NATIVE_STOP[i]) == len && memcmp(s, NATIVE_STOP[i], len) == 0)
            return 1;
    return 0;
}

/* Build FTS5 MATCH from a planner string. Planner guarantees lowercase
   alphanumeric tokens (M0 §11). Stopwords are filtered; content terms are
   joined with AND; up to 8. */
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
        if (tl < 2 || is_stop_len(s, tl)) continue;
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

    int fetch_limit = 100;
    if (req->max_results && (int)req->max_results > fetch_limit) fetch_limit = (int)req->max_results;
    if (fetch_limit > 500) fetch_limit = 500;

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

    /* Build host-filter SQL fragments (pushed into the candidate CTE). */
    char inc_frag[512] = {0}, exc_frag[512] = {0};
    if (req->include_hosts_count > 0) {
        size_t off = 0;
        off += (size_t)snprintf(inc_frag + off, sizeof inc_frag - off,
            " AND EXISTS (SELECT 1 FROM %spage pg2 JOIN %slink l2 ON l2.id=pg2.link_id "
            "JOIN %ssource s2 ON s2.id=l2.source_id JOIN %sdomain d2 ON d2.id=s2.domain_id "
            "WHERE pg2.id=p.page_id AND d2.host IN (", pre, pre, pre, pre);
        for (int i = 0; i < req->include_hosts_count && off + 4 < sizeof inc_frag; i++) {
            if (i > 0) { memcpy(inc_frag + off, ",", 1); off++; }
            memcpy(inc_frag + off, "?", 1); off++;
            inc_frag[off] = 0;
        }
        snprintf(inc_frag + off, sizeof inc_frag - off, "))");
    }
    if (req->exclude_hosts_count > 0) {
        size_t off = 0;
        off += (size_t)snprintf(exc_frag + off, sizeof exc_frag - off,
            " AND NOT EXISTS (SELECT 1 FROM %spage pg2 JOIN %slink l2 ON l2.id=pg2.link_id "
            "JOIN %ssource s2 ON s2.id=l2.source_id JOIN %sdomain d2 ON d2.id=s2.domain_id "
            "WHERE pg2.id=p.page_id AND d2.host IN (", pre, pre, pre, pre);
        for (int i = 0; i < req->exclude_hosts_count && off + 4 < sizeof exc_frag; i++) {
            if (i > 0) { memcpy(exc_frag + off, ",", 1); off++; }
            memcpy(exc_frag + off, "?", 1); off++;
            exc_frag[off] = 0;
        }
        snprintf(exc_frag + off, sizeof exc_frag - off, "))");
    }

    char sql[4096];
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
        "    %s %s "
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
        pre, pre, pre, pre, inc_frag, exc_frag, pre, pre, pre, pre, pre);

    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) != SQLITE_OK) {
        set_err(p, "internal_error", "prepare failed", 0);
        return -1;
    }
    int bi = 1;
    sqlite3_bind_text(st, bi++, match, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, bi++, coll, -1, SQLITE_STATIC);
    for (int i = 0; i < req->include_hosts_count; i++)
        sqlite3_bind_text(st, bi++, req->include_hosts[i], -1, SQLITE_STATIC);
    for (int i = 0; i < req->exclude_hosts_count; i++)
        sqlite3_bind_text(st, bi++, req->exclude_hosts[i], -1, SQLITE_STATIC);
    sqlite3_bind_int(st, bi++, fetch_limit);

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