#include "db.h"
#include <sqlite3.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <ctype.h>
#include <time.h>

int db_migrate(sqlite3 *h);

struct ms_db { sqlite3 *h; int memory_attached; };

static int exec(sqlite3 *h, const char *sql) {
    char *err = NULL;
    if (sqlite3_exec(h, sql, NULL, NULL, &err) != SQLITE_OK) {
        fprintf(stderr, "sqlite: %s\n", err ? err : "?");
        sqlite3_free(err);
        return -1;
    }
    return 0;
}

static const char *SESSION_SCHEMA =
"CREATE TABLE turn ("
" id INTEGER PRIMARY KEY,"
" seq INTEGER NOT NULL UNIQUE,"
" role TEXT NOT NULL CHECK (role IN ('user','system')),"
" content TEXT NOT NULL,"
" created_at INTEGER NOT NULL);"
"CREATE TABLE query ("
" id INTEGER PRIMARY KEY,"
" turn_id INTEGER NOT NULL,"
" perspective TEXT NOT NULL,"
" query_text TEXT NOT NULL,"
" status TEXT NOT NULL DEFAULT 'pending'"
"   CHECK (status IN ('pending','running','complete','failed')),"
" FOREIGN KEY (turn_id) REFERENCES turn(id));"
"CREATE TABLE search_result ("
" id INTEGER PRIMARY KEY,"
" query_id INTEGER NOT NULL,"
" provider TEXT NOT NULL,"
" provider_rank INTEGER,"
" memory_link_id INTEGER,"
" canonical_url TEXT NOT NULL,"
" title TEXT,"
" snippet TEXT,"
" published_at INTEGER,"
" rank_score REAL CHECK (rank_score IS NULL OR"
"   (rank_score >= 0.0 AND rank_score <= 1.0)),"
" accepted INTEGER NOT NULL DEFAULT 0 CHECK (accepted IN (0,1)),"
" FOREIGN KEY (query_id) REFERENCES query(id));";

static const char *MEMORY_SCHEMA =
"CREATE TABLE IF NOT EXISTS meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);"
"CREATE TABLE IF NOT EXISTS domain ("
" id INTEGER PRIMARY KEY,"
" host TEXT NOT NULL UNIQUE,"
" first_seen INTEGER NOT NULL,"
" last_seen INTEGER NOT NULL);"
"CREATE TABLE IF NOT EXISTS source ("
" id INTEGER PRIMARY KEY,"
" domain_id INTEGER NOT NULL,"
" path_key TEXT,"
" primary_url TEXT,"
" title TEXT,"
" origin TEXT NOT NULL DEFAULT 'unknown'"
"   CHECK (origin IN ('human','ai','mixed','unknown')),"
" authority REAL NOT NULL DEFAULT 0.0"
"   CHECK (authority >= 0.0 AND authority <= 1.0),"
" authority_source TEXT NOT NULL DEFAULT 'computed'"
"   CHECK (authority_source IN ('user','imported','computed')),"
" preferred INTEGER NOT NULL DEFAULT 0 CHECK (preferred IN (0,1)),"
" blocked INTEGER NOT NULL DEFAULT 0 CHECK (blocked IN (0,1)),"
" recrawl INTEGER NOT NULL DEFAULT 0 CHECK (recrawl IN (0,1)),"
" created_at INTEGER NOT NULL,"
" last_seen INTEGER NOT NULL,"
" FOREIGN KEY (domain_id) REFERENCES domain(id));"
"CREATE TABLE IF NOT EXISTS link ("
" id INTEGER PRIMARY KEY,"
" source_id INTEGER NOT NULL,"
" canonical_url TEXT NOT NULL UNIQUE,"
" first_seen INTEGER NOT NULL,"
" last_seen INTEGER NOT NULL,"
" FOREIGN KEY (source_id) REFERENCES source(id));"
"CREATE TABLE IF NOT EXISTS source_policy ("
" source_id INTEGER PRIMARY KEY,"
" use_for_search INTEGER NOT NULL DEFAULT 1 CHECK (use_for_search IN (0,1)),"
" use_for_crawl INTEGER NOT NULL DEFAULT 1 CHECK (use_for_crawl IN (0,1)),"
" use_for_recrawl INTEGER NOT NULL DEFAULT 0 CHECK (use_for_recrawl IN (0,1)),"
" user_weight REAL NOT NULL DEFAULT 0.0,"
" FOREIGN KEY (source_id) REFERENCES source(id));"
"CREATE TABLE IF NOT EXISTS page ("
" id INTEGER PRIMARY KEY,"
" link_id INTEGER NOT NULL UNIQUE,"
" final_url TEXT NOT NULL,"
" title TEXT,"
" status_code INTEGER NOT NULL,"
" content_type TEXT,"
" bytes INTEGER NOT NULL,"
" content_hash TEXT NOT NULL,"
" extraction_version INTEGER NOT NULL DEFAULT 1,"
" discovered_via TEXT NOT NULL DEFAULT 'manual'"
"   CHECK (discovered_via IN ('manual','discovered','declared','provider')),"
" fetched_at INTEGER NOT NULL,"
" FOREIGN KEY (link_id) REFERENCES link(id));"
"CREATE TABLE IF NOT EXISTS passage ("
" id INTEGER PRIMARY KEY,"
" page_id INTEGER NOT NULL,"
" ordinal INTEGER NOT NULL CHECK (ordinal >= 1),"
" text TEXT NOT NULL CHECK (length(text) BETWEEN 20 AND 2000),"
" text_hash TEXT NOT NULL,"
" UNIQUE(page_id, ordinal),"
" UNIQUE(page_id, text_hash),"
" FOREIGN KEY (page_id) REFERENCES page(id) ON DELETE CASCADE);"
"CREATE TABLE IF NOT EXISTS scenario ("
" id INTEGER PRIMARY KEY,"
" name TEXT NOT NULL UNIQUE,"
" created_at INTEGER NOT NULL);"
"CREATE TABLE IF NOT EXISTS source_scenario ("
" source_id INTEGER NOT NULL,"
" scenario_id INTEGER NOT NULL,"
" PRIMARY KEY (source_id, scenario_id),"
" FOREIGN KEY (source_id) REFERENCES source(id),"
" FOREIGN KEY (scenario_id) REFERENCES scenario(id));"
"CREATE TABLE IF NOT EXISTS cache ("
" provider TEXT NOT NULL,"
" query TEXT NOT NULL,"
" results_json TEXT NOT NULL,"
" ts INTEGER NOT NULL,"
" PRIMARY KEY (provider, query));";

int db_memory_init(const char *path) {
    sqlite3 *h = NULL;
    if (sqlite3_open(path, &h) != SQLITE_OK) { sqlite3_close(h); return -1; }
    exec(h, "PRAGMA foreign_keys=ON;");
    /* Idempotently ensure the base schema. Running this unconditionally repairs
       partial/legacy databases that have a `meta` table but are missing base
       tables (which previously made db_migrate emit "no such table" errors). */
    if (exec(h, MEMORY_SCHEMA) != 0) { sqlite3_close(h); return -1; }
    /* FTS5 contentless_delete needs SQLite 3.43+; fall back on older builds. */
    const char *fts = sqlite3_libversion_number() >= 3043000
        ? "CREATE VIRTUAL TABLE IF NOT EXISTS passage_fts USING fts5(text, content='', contentless_delete=1, tokenize='unicode61 tokenchars ''_-.''');"
        : "CREATE VIRTUAL TABLE IF NOT EXISTS passage_fts USING fts5(text, content='', tokenize='unicode61 tokenchars ''_-.''');";
    exec(h, fts);
    /* Seed the schema version for brand-new databases; existing rows are kept. */
    exec(h, "INSERT OR IGNORE INTO meta(key,value) VALUES('schema_version','4');");
    if (db_migrate(h) != 0) { sqlite3_close(h); return -1; }
    sqlite3_close(h);
    return 0;
}

int db_session_open(ms_db_t **out, const char *memory_path, int *memory_ok) {
    ms_db_t *d = calloc(1, sizeof *d);
    if (!d) return -1;
    if (sqlite3_open_v2(":memory:", &d->h,
                    SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_URI,
                    NULL) != SQLITE_OK) {
    free(d); return -1;
}
    exec(d->h, "PRAGMA foreign_keys=ON;");
    exec(d->h, "PRAGMA busy_timeout=2500;");
    if (exec(d->h, SESSION_SCHEMA) != 0) { sqlite3_close(d->h); free(d); return -1; }

    if (memory_ok) *memory_ok = 0;
    if (memory_path && memory_path[0]) {
        char sql[2048];
        snprintf(sql, sizeof sql,
                 "ATTACH DATABASE 'file:%s?mode=ro' AS mem;", memory_path);
        if (exec(d->h, sql) == 0) {
            sqlite3_stmt *st = NULL;
            int ver = -1;
            if (sqlite3_prepare_v2(d->h,
                "SELECT value FROM mem.meta WHERE key='schema_version'",
                -1, &st, NULL) == SQLITE_OK) {
                if (sqlite3_step(st) == SQLITE_ROW && sqlite3_column_text(st, 0))
                    ver = atoi((const char *)sqlite3_column_text(st, 0));
                sqlite3_finalize(st);
            }
            if (ver >= 1) {
                d->memory_attached = 1;
                if (memory_ok) *memory_ok = 1;
            } else {
                exec(d->h, "DETACH DATABASE mem;");
            }
        }
    }
    *out = d;
    return 0;
}

void db_close(ms_db_t *d) {
    if (!d) return;
    if (d->memory_attached) exec(d->h, "DETACH DATABASE mem;");
    sqlite3_close(d->h);
    free(d);
}

sqlite3 *db_handle(ms_db_t *db) { return db ? db->h : NULL; }

int db_memory_attached(ms_db_t *d) { return d && d->memory_attached; }

int db_insert_turn(ms_db_t *d, int seq, const char *role,
                   const char *content, int64_t *out_id) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(d->h,
        "INSERT INTO turn(seq,role,content,created_at) VALUES(?,?,?,?)",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(st, 1, seq);
    sqlite3_bind_text(st, 2, role, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 3, content, -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 4, (int64_t)time(NULL));
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    if (out_id) *out_id = sqlite3_last_insert_rowid(d->h);
    return 0;
}

int db_insert_query(ms_db_t *d, int64_t turn_id, const char *persp,
                    const char *text, int64_t *out_id) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(d->h,
        "INSERT INTO query(turn_id,perspective,query_text) VALUES(?,?,?)",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, turn_id);
    sqlite3_bind_text(st, 2, persp, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 3, text, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    if (out_id) *out_id = sqlite3_last_insert_rowid(d->h);
    return 0;
}

int db_find_query(ms_db_t *d, int64_t turn_id, const char *persp, int64_t *out_id) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(d->h,
        "SELECT id FROM query WHERE turn_id=? AND perspective=? ORDER BY id DESC LIMIT 1",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, turn_id);
    sqlite3_bind_text(st, 2, persp, -1, SQLITE_STATIC);
    int found = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        if (out_id) *out_id = sqlite3_column_int64(st, 0);
        found = 1;
    }
    sqlite3_finalize(st);
    return found ? 0 : -1;
}

int db_insert_search_result(ms_db_t *d, int64_t qid,
                            const char *provider, int provider_rank,
                            int64_t memory_link_id,
                            const char *url, const char *title,
                            const char *snippet, long long published_at,
                            double rank_score, int64_t *out_id) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(d->h,
        "INSERT INTO search_result(query_id,provider,provider_rank,"
        " memory_link_id,canonical_url,title,snippet,published_at,rank_score)"
        " VALUES(?,?,?,?,?,?,?,?,?)", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, qid);
    sqlite3_bind_text(st, 2, provider, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 3, provider_rank);
    if (memory_link_id > 0) sqlite3_bind_int64(st, 4, memory_link_id);
    else                    sqlite3_bind_null(st, 4);
    sqlite3_bind_text(st, 5, url, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 6, title ? title : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 7, snippet ? snippet : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 8, published_at);
    sqlite3_bind_double(st, 9, rank_score);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    if (out_id) *out_id = sqlite3_last_insert_rowid(d->h);
    return 0;
}

int db_lookup_link(ms_db_t *d, const char *url, int64_t *link_id) {
    if (!d || !d->memory_attached) return 1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(d->h,
        "SELECT id FROM mem.link WHERE canonical_url=?", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(st, 1, url, -1, SQLITE_STATIC);
    int found = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        if (link_id) *link_id = sqlite3_column_int64(st, 0);
        found = 1;
    }
    sqlite3_finalize(st);
    return found ? 0 : 1;
}

int db_lookup_authority(ms_db_t *d, const char *url,
                        double *authority, int *blocked) {
    if (!d || !d->memory_attached) return 1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(d->h,
        "SELECT s.authority, s.blocked FROM mem.link l "
        "JOIN mem.source s ON s.id=l.source_id "
        "WHERE l.canonical_url=?", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, url, -1, SQLITE_STATIC);
    int found = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        if (authority) *authority = sqlite3_column_double(st, 0);
        if (blocked)   *blocked   = sqlite3_column_int(st, 1);
        found = 1;
    }
    sqlite3_finalize(st);
    return found ? 0 : 1;
}

int db_corpus_tables_present(ms_db_t *db) {
    if (!db || !db->memory_attached) return 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h,
        "SELECT 1 FROM mem.sqlite_master "
        "WHERE name='passage_fts' LIMIT 1",
        -1, &st, NULL) != SQLITE_OK) return 0;
    int present = (sqlite3_step(st) == SQLITE_ROW);
    sqlite3_finalize(st);
    return present;
}

/* ---- M2 acquisition ---- */

static const char *fnv1a_hex(const char *s, char out[17]) {
    unsigned long long h = 1469598103934665603ULL; /* FNV-1a 64 offset basis */
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= *p;
        h *= 1099511628211ULL;
    }
    snprintf(out, 17, "%016llx", h);
    return out;
}

int db_corpus_open_rw(const char *path, ms_db_t **out) {
    return db_corpus_open_rw_ex(path, out, 1);
}

int db_corpus_open_rw_ex(const char *path, ms_db_t **out, int create_if_missing) {
    if (!out) return -1;
    *out = NULL;
    if (!create_if_missing) {
        /* Fail closed if the corpus file does not exist. */
        FILE *f = fopen(path, "rb");
        if (!f) return -1;
        fclose(f);
    }
    if (db_memory_init(path) != 0) return -1;   /* bootstrap schema if missing */
    ms_db_t *d = calloc(1, sizeof *d);
    if (!d) return -1;
    int flags = SQLITE_OPEN_READWRITE;
    if (create_if_missing) flags |= SQLITE_OPEN_CREATE;
    if (sqlite3_open_v2(path, &d->h, flags, NULL) != SQLITE_OK) {
        sqlite3_close(d->h); free(d); return -1;
    }
    exec(d->h, "PRAGMA foreign_keys=ON;");
    exec(d->h, "PRAGMA busy_timeout=2500;");
    if (db_migrate(d->h) != 0) { sqlite3_close(d->h); free(d); return -1; }
    d->memory_attached = 0;
    *out = d;
    return 0;
}

/* Resolve-or-create domain by host; returns id. */
static int64_t resolve_domain(ms_db_t *d, const char *host, long long now) {
    sqlite3_stmt *st = NULL;
    int64_t id = 0;
    if (sqlite3_prepare_v2(d->h, "SELECT id FROM domain WHERE host=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, host, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) id = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    if (id) return id;
    if (sqlite3_prepare_v2(d->h,
        "INSERT INTO domain(host,first_seen,last_seen) VALUES(?,?,?)",
        -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_text(st, 1, host, -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 2, now);
    sqlite3_bind_int64(st, 3, now);
    if (sqlite3_step(st) != SQLITE_DONE) { sqlite3_finalize(st); return 0; }
    sqlite3_finalize(st);
    return sqlite3_last_insert_rowid(d->h);
}

/* Resolve-or-create source by (domain_id, path_key); returns id. */
static int64_t resolve_source(ms_db_t *d, int64_t domain_id, const char *path_key,
                              const char *primary_url, long long now) {
    sqlite3_stmt *st = NULL;
    int64_t id = 0;
    if (sqlite3_prepare_v2(d->h,
        "SELECT id FROM source WHERE domain_id=? AND path_key=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, domain_id);
        sqlite3_bind_text(st, 2, path_key, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) id = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    if (id) return id;
    if (sqlite3_prepare_v2(d->h,
        "INSERT INTO source(domain_id,path_key,primary_url,created_at,last_seen)"
        " VALUES(?,?,?,?,?)",
        -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, domain_id);
    sqlite3_bind_text(st, 2, path_key, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 3, primary_url, -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 4, now);
    sqlite3_bind_int64(st, 5, now);
    if (sqlite3_step(st) != SQLITE_DONE) { sqlite3_finalize(st); return 0; }
    sqlite3_finalize(st);
    return sqlite3_last_insert_rowid(d->h);
}

#define CURRENT_EXTRACTION_VERSION 1

int db_acquire_page(ms_db_t *db, const corpus_page_t *page, int64_t *out_page_id) {
    if (!db || !page) return -1;
    long long now = (long long)time(NULL);

    exec(db->h, "BEGIN IMMEDIATE");
    sqlite3_stmt *st = NULL;

    /* Duplicate canonical entry URL → success no-op. */
    int64_t link_id = 0;
    if (sqlite3_prepare_v2(db->h, "SELECT id FROM link WHERE canonical_url=?",
                           -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, page->canonical_url, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) link_id = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    /* Duplicate canonical entry URL: handle recrawl revision. */
    int64_t page_id = 0;
    char old_hash[128] = {0};
    int old_ev = 0;
    if (link_id) {
        sqlite3_stmt *ps = NULL;
        if (sqlite3_prepare_v2(db->h, "SELECT id,content_hash,extraction_version FROM page WHERE link_id=?",
                               -1, &ps, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(ps, 1, link_id);
            if (sqlite3_step(ps) == SQLITE_ROW) {
                page_id = sqlite3_column_int64(ps, 0);
                const char *h = (const char *)sqlite3_column_text(ps, 1);
                if (h) snprintf(old_hash, sizeof old_hash, "%s", h);
                old_ev = sqlite3_column_int(ps, 2);
            }
            sqlite3_finalize(ps);
        }
        /* Identical content + same extraction version: no-op except freshness. */
        if (page_id && strcmp(old_hash, page->content_hash ? page->content_hash : "") == 0 &&
            old_ev == CURRENT_EXTRACTION_VERSION) {
            /* update last_seen on link */
            sqlite3_stmt *ls = NULL;
            if (sqlite3_prepare_v2(db->h, "UPDATE link SET last_seen=? WHERE id=?",
                                   -1, &ls, NULL) == SQLITE_OK) {
                sqlite3_bind_int64(ls, 1, now); sqlite3_bind_int64(ls, 2, link_id);
                sqlite3_step(ls); sqlite3_finalize(ls);
            }
            exec(db->h, "COMMIT");
            if (out_page_id) *out_page_id = page_id;
            return 1;
        }
        /* Changed content: apply revision below (fall through with page_id set). */
    }

    /* Changed-content revision path: update the existing page in place. */
    if (page_id) {
        /* Create an immutable snapshot of the prior revision. */
        sqlite3_stmt *ss = NULL;
        if (sqlite3_prepare_v2(db->h,
            "INSERT INTO page_snapshot(page_id,fetched_at,content_hash,extraction_version,note) "
            "SELECT id, fetched_at, content_hash, extraction_version, 'prior revision' FROM page WHERE id=?",
            -1, &ss, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(ss, 1, page_id);
            sqlite3_step(ss); sqlite3_finalize(ss);
        }
        /* Update the current page row. */
        sqlite3_stmt *up = NULL;
        if (sqlite3_prepare_v2(db->h,
            "UPDATE page SET final_url=?,title=?,status_code=?,content_type=?,bytes=?,"
            "content_hash=?,fetched_at=?,raw_body=?,parse_status=?,parse_note=?,extraction_version=? WHERE id=?",
            -1, &up, NULL) == SQLITE_OK) {
            sqlite3_bind_text(up, 1, page->final_url, -1, SQLITE_STATIC);
            sqlite3_bind_text(up, 2, page->title, -1, SQLITE_STATIC);
            sqlite3_bind_int(up, 3, page->status_code);
            sqlite3_bind_text(up, 4, page->content_type, -1, SQLITE_STATIC);
            sqlite3_bind_int64(up, 5, page->bytes);
            sqlite3_bind_text(up, 6, page->content_hash, -1, SQLITE_STATIC);
            sqlite3_bind_int64(up, 7, now);
            sqlite3_bind_blob(up, 8, page->raw_body, (int)page->raw_len, SQLITE_TRANSIENT);
            sqlite3_bind_int(up, 9, page->parse_status);
            sqlite3_bind_text(up, 10, page->parse_note, -1, SQLITE_STATIC);
            sqlite3_bind_int(up, 11, CURRENT_EXTRACTION_VERSION);
            sqlite3_bind_int64(up, 12, page_id);
            sqlite3_step(up); sqlite3_finalize(up);
        }
        /* Replace passages: delete old (and their FTS entries), insert new. */
        /* Remove stale FTS entries for the old passages before deleting them. */
        sqlite3_stmt *df = NULL;
        if (sqlite3_prepare_v2(db->h,
            "DELETE FROM passage_fts WHERE rowid IN (SELECT id FROM passage WHERE page_id=?)",
            -1, &df, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(df, 1, page_id);
            sqlite3_step(df); sqlite3_finalize(df);
        }
        sqlite3_stmt *dp = NULL;
        if (sqlite3_prepare_v2(db->h, "DELETE FROM passage WHERE page_id=?", -1, &dp, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(dp, 1, page_id);
            sqlite3_step(dp); sqlite3_finalize(dp);
        }
        for (size_t i = 0; i < page->passage_count; i++) {
            sqlite3_stmt *ip = NULL;
            if (sqlite3_prepare_v2(db->h,
                "INSERT OR IGNORE INTO passage(page_id,ordinal,text,text_hash) VALUES(?,?,?,?)",
                -1, &ip, NULL) != SQLITE_OK) continue;
            /* compute text_hash via passage text hash? use simple; reuse existing hash path */
            sqlite3_bind_int64(ip, 1, page_id);
            sqlite3_bind_int(ip, 2, (int)i + 1);
            sqlite3_bind_text(ip, 3, page->passages[i], -1, SQLITE_STATIC);
            sqlite3_bind_text(ip, 4, page->passages[i], -1, SQLITE_STATIC);
            if (sqlite3_step(ip) == SQLITE_DONE) {
                int64_t new_pid = sqlite3_last_insert_rowid(db->h);
                sqlite3_stmt *fp = NULL;
                if (sqlite3_prepare_v2(db->h,
                    "INSERT INTO passage_fts(rowid,text) VALUES(?,?)",
                    -1, &fp, NULL) == SQLITE_OK) {
                    sqlite3_bind_int64(fp, 1, new_pid);
                    sqlite3_bind_text(fp, 2, page->passages[i], -1, SQLITE_STATIC);
                    sqlite3_step(fp);
                    sqlite3_finalize(fp);
                }
            }
            sqlite3_finalize(ip);
        }
        /* update link last_seen */
        sqlite3_stmt *ls = NULL;
        if (sqlite3_prepare_v2(db->h, "UPDATE link SET last_seen=? WHERE id=?",
                               -1, &ls, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(ls, 1, now); sqlite3_bind_int64(ls, 2, link_id);
            sqlite3_step(ls); sqlite3_finalize(ls);
        }
        exec(db->h, "COMMIT");
        if (out_page_id) *out_page_id = page_id;
        return 0; /* changed */
    }

    int64_t domain_id = resolve_domain(db, page->host, now);
    if (!domain_id) { exec(db->h, "ROLLBACK"); return -1; }
    int64_t source_id = resolve_source(db, domain_id, page->path_key,
                                       page->canonical_url, now);
    if (!source_id) { exec(db->h, "ROLLBACK"); return -1; }

    if (sqlite3_prepare_v2(db->h,
        "INSERT INTO link(source_id,canonical_url,first_seen,last_seen) VALUES(?,?,?,?)",
        -1, &st, NULL) != SQLITE_OK) { exec(db->h, "ROLLBACK"); return -1; }
    sqlite3_bind_int64(st, 1, source_id);
    sqlite3_bind_text(st, 2, page->canonical_url, -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 3, now);
    sqlite3_bind_int64(st, 4, now);
    if (sqlite3_step(st) != SQLITE_DONE) { sqlite3_finalize(st); exec(db->h, "ROLLBACK"); return -1; }
    sqlite3_finalize(st);
    link_id = sqlite3_last_insert_rowid(db->h);

    if (sqlite3_prepare_v2(db->h,
        "INSERT INTO page(link_id,final_url,title,status_code,content_type,bytes,"
        " content_hash,extraction_version,discovered_via,fetched_at,raw_body,parse_status,parse_note)"
        " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)",
        -1, &st, NULL) != SQLITE_OK) { exec(db->h, "ROLLBACK"); return -1; }
    sqlite3_bind_int64(st, 1, link_id);
    sqlite3_bind_text(st, 2, page->final_url, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 3, page->title ? page->title : "", -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 4, page->status_code);
    sqlite3_bind_text(st, 5, page->content_type ? page->content_type : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 6, page->bytes);
    sqlite3_bind_text(st, 7, page->content_hash, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 8, CURRENT_EXTRACTION_VERSION);
    sqlite3_bind_text(st, 9, "manual", -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 10, now);
    if (page->raw_body && page->raw_len)
        sqlite3_bind_blob(st, 11, page->raw_body, (int)page->raw_len, SQLITE_STATIC);
    else
        sqlite3_bind_null(st, 11);
    sqlite3_bind_int(st, 12, page->parse_status);
    sqlite3_bind_text(st, 13, page->parse_note ? page->parse_note : "", -1, SQLITE_STATIC);
    if (sqlite3_step(st) != SQLITE_DONE) { sqlite3_finalize(st); exec(db->h, "ROLLBACK"); return -1; }
    sqlite3_finalize(st);
    int64_t new_page_id = sqlite3_last_insert_rowid(db->h);

    for (size_t i = 0; i < page->passage_count; i++) {
        const char *txt = page->passages[i];
        if (!txt) continue;
        char hash[17]; fnv1a_hex(txt, hash);
        if (sqlite3_prepare_v2(db->h,
            "INSERT OR IGNORE INTO passage(page_id,ordinal,text,text_hash) VALUES(?,?,?,?)",
            -1, &st, NULL) != SQLITE_OK) { exec(db->h, "ROLLBACK"); return -1; }
            sqlite3_bind_int64(st, 1, new_page_id);
        sqlite3_bind_int(st, 2, (int)(i + 1));
        sqlite3_bind_text(st, 3, txt, -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 4, hash, -1, SQLITE_STATIC);
        if (sqlite3_step(st) != SQLITE_DONE) { sqlite3_finalize(st); exec(db->h, "ROLLBACK"); return -1; }
        sqlite3_finalize(st);
        int64_t pid = sqlite3_last_insert_rowid(db->h);
        if (sqlite3_prepare_v2(db->h,
            "INSERT INTO passage_fts(rowid,text) VALUES(?,?)",
            -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(st, 1, pid);
            sqlite3_bind_text(st, 2, txt, -1, SQLITE_STATIC);
            sqlite3_step(st);
            sqlite3_finalize(st);
        }
    }

    exec(db->h, "COMMIT");
    if (out_page_id) *out_page_id = new_page_id;
    return 0;
}

int db_corpus_integrity_check(ms_db_t *db) {
    if (!db) return -1;
    char *err = NULL;
    if (sqlite3_exec(db->h, "INSERT INTO passage_fts(passage_fts) VALUES('integrity-check')",
                     NULL, NULL, &err) != SQLITE_OK) {
        sqlite3_free(err);
        return -1;
    }
    return 0;
}

/* ---- schema migration v4 -> v5 ---- */

static int table_exists(sqlite3 *h, const char *name) {
    sqlite3_stmt *st = NULL;
    int found = 0;
    if (sqlite3_prepare_v2(h, "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?",
                           -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, name, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) found = 1;
        sqlite3_finalize(st);
    }
    return found;
}

static int col_exists(sqlite3 *h, const char *table, const char *col) {
    char sql[128];
    snprintf(sql, sizeof sql, "PRAGMA table_info(%s)", table);
    sqlite3_stmt *st = NULL;
    int found = 0;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char *name = (const char *)sqlite3_column_text(st, 1);
            if (name && strcmp(name, col) == 0) { found = 1; break; }
        }
        sqlite3_finalize(st);
    }
    return found;
}

/* ---- meta key/value accessors ---- */
int meta_get(sqlite3 *h, const char *key, char *out, size_t cap) {
    if (!h || !key || !out || cap == 0) return -1;
    out[0] = 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, "SELECT value FROM meta WHERE key=?", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(st, 1, key, -1, SQLITE_STATIC);
    int rc = -1;
    if (sqlite3_step(st) == SQLITE_ROW) {
        const char *v = (const char *)sqlite3_column_text(st, 0);
        if (v) { snprintf(out, cap, "%s", v); rc = 0; }
    }
    sqlite3_finalize(st);
    return rc;
}

int meta_set(sqlite3 *h, const char *key, const char *val) {
    if (!h || !key) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h,
        "INSERT INTO meta(key,value) VALUES(?,?) "
        "ON CONFLICT(key) DO UPDATE SET value=excluded.value", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(st, 1, key, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, val ? val : "", -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? 0 : -1;
}

int db_migrate(sqlite3 *h) {
    if (!h) return -1;
    if (exec(h, "BEGIN IMMEDIATE;") != 0) return -1;
    if (exec(h,
        "CREATE TABLE IF NOT EXISTS frontier("
        " id INTEGER PRIMARY KEY, url TEXT NOT NULL UNIQUE, depth INTEGER NOT NULL DEFAULT 0,"
        " priority REAL NOT NULL DEFAULT 0.0, state INTEGER NOT NULL DEFAULT 0,"
        " attempts INTEGER NOT NULL DEFAULT 0, last_error TEXT,"
        " enqueued_at INTEGER NOT NULL, updated_at INTEGER NOT NULL);") != 0 ||
        exec(h,
        "CREATE TABLE IF NOT EXISTS crawl_host_state("
        " host TEXT PRIMARY KEY, crawl_delay_ms INTEGER NOT NULL DEFAULT 0,"
        " last_request_at INTEGER NOT NULL DEFAULT 0, in_flight INTEGER NOT NULL DEFAULT 0);") != 0 ||
        exec(h,
        "CREATE TABLE IF NOT EXISTS crawl_run("
        " id INTEGER PRIMARY KEY, seed TEXT, started_at INTEGER NOT NULL,"
        " finished_at INTEGER, pages INTEGER NOT NULL DEFAULT 0,"
        " added INTEGER NOT NULL DEFAULT 0, status TEXT NOT NULL DEFAULT 'running');") != 0 ||
        exec(h,
        "CREATE TABLE IF NOT EXISTS robots_cache("
        " host TEXT PRIMARY KEY, body TEXT, fetched_at INTEGER NOT NULL);") != 0 ||
        exec(h,
        "CREATE TABLE IF NOT EXISTS edge("
        " id INTEGER PRIMARY KEY, src_url TEXT NOT NULL, dst_url TEXT NOT NULL,"
        " first_seen INTEGER NOT NULL, UNIQUE(src_url,dst_url));") != 0 ||
        exec(h,
        "CREATE TABLE IF NOT EXISTS source_registry("
        " id INTEGER PRIMARY KEY, url TEXT NOT NULL UNIQUE, host TEXT NOT NULL,"
        " title TEXT, description TEXT, keywords TEXT, anchor_text TEXT,"
        " discovered_via TEXT NOT NULL DEFAULT 'discovery',"
        " depth INTEGER NOT NULL DEFAULT 0, relevance_score REAL NOT NULL DEFAULT 0.0,"
        " scraped INTEGER NOT NULL DEFAULT 0, scrape_status TEXT,"
        " first_seen INTEGER NOT NULL, last_seen INTEGER NOT NULL);") != 0 ||
        exec(h, "CREATE INDEX IF NOT EXISTS idx_registry_host ON source_registry(host);") != 0 ||
        exec(h, "CREATE INDEX IF NOT EXISTS idx_registry_rel ON source_registry(relevance_score DESC);") != 0) {
        exec(h, "ROLLBACK;");
        return -1;
    }
    /* v7: named collections (many-to-many labels). */
    if (exec(h,
        "CREATE TABLE IF NOT EXISTS collection("
        " id INTEGER PRIMARY KEY, name TEXT NOT NULL UNIQUE,"
        " created_at INTEGER NOT NULL);") != 0 ||
        exec(h,
        "CREATE TABLE IF NOT EXISTS page_collection("
        " page_id INTEGER NOT NULL, collection_id INTEGER NOT NULL,"
        " PRIMARY KEY (page_id, collection_id));") != 0) {
        exec(h, "ROLLBACK;");
        return -1;
    }
    exec(h, "CREATE INDEX IF NOT EXISTS idx_pc_coll ON page_collection(collection_id);");
    exec(h, "INSERT OR IGNORE INTO meta(key,value) VALUES('active_collection','default');");
    exec(h, "INSERT OR IGNORE INTO collection(name,created_at) "
            "SELECT 'default', CAST(strftime('%s','now') AS INTEGER) "
            "WHERE NOT EXISTS (SELECT 1 FROM collection WHERE name='default');");
    /* Backfill existing pages into 'default' only when no labels exist yet. */
    exec(h, "INSERT OR IGNORE INTO page_collection(page_id,collection_id) "
            "SELECT p.id, c.id FROM page p, collection c "
            "WHERE c.name='default' AND NOT EXISTS (SELECT 1 FROM page_collection);");
    if (!col_exists(h, "page", "raw_body"))
        exec(h, "ALTER TABLE page ADD COLUMN raw_body BLOB;");
    if (!col_exists(h, "page", "parse_status"))
        exec(h, "ALTER TABLE page ADD COLUMN parse_status INTEGER NOT NULL DEFAULT 0;");
    if (!col_exists(h, "page", "parse_note"))
        exec(h, "ALTER TABLE page ADD COLUMN parse_note TEXT;");
    if (!col_exists(h, "source", "path_key"))
        exec(h, "ALTER TABLE source ADD COLUMN path_key TEXT;");
    /* v8: compact storage + dedup sketches + freshness. */
    if (!col_exists(h, "page", "etag"))
        exec(h, "ALTER TABLE page ADD COLUMN etag TEXT;");
    if (!col_exists(h, "page", "last_modified"))
        exec(h, "ALTER TABLE page ADD COLUMN last_modified TEXT;");
    if (!col_exists(h, "page", "simhash"))
        exec(h, "ALTER TABLE page ADD COLUMN simhash TEXT;");
    if (!col_exists(h, "page", "minhash"))
        exec(h, "ALTER TABLE page ADD COLUMN minhash BLOB;");
    if (!col_exists(h, "frontier", "next_crawl_at"))
        exec(h, "ALTER TABLE frontier ADD COLUMN next_crawl_at INTEGER NOT NULL DEFAULT 0;");
    if (exec(h,
        "CREATE TABLE IF NOT EXISTS minhash_band("
        " band INTEGER NOT NULL, bucket INTEGER NOT NULL, page_id INTEGER NOT NULL,"
        " PRIMARY KEY (band, bucket, page_id));") != 0 ||
        exec(h, "CREATE INDEX IF NOT EXISTS idx_mh_band ON minhash_band(band, bucket);") != 0) {
        exec(h, "ROLLBACK;");
        return -1;
    }
    /* v9: non-destructive boilerplate flag + per-entry frontier scope. */
    if (!col_exists(h, "passage", "boilerplate"))
        exec(h, "ALTER TABLE passage ADD COLUMN boilerplate INTEGER NOT NULL DEFAULT 0;");
    if (!col_exists(h, "frontier", "scope"))
        exec(h, "ALTER TABLE frontier ADD COLUMN scope TEXT NOT NULL DEFAULT 'external';");
    if (!col_exists(h, "frontier", "scope_value"))
        exec(h, "ALTER TABLE frontier ADD COLUMN scope_value TEXT NOT NULL DEFAULT '';");
    /* v10: durable job leases + worker ownership. */
    if (!col_exists(h, "frontier", "owner"))
        exec(h, "ALTER TABLE frontier ADD COLUMN owner TEXT;");
    if (!col_exists(h, "frontier", "lease_until"))
        exec(h, "ALTER TABLE frontier ADD COLUMN lease_until INTEGER NOT NULL DEFAULT 0;");
    if (!col_exists(h, "crawl_run", "worker_id"))
        exec(h, "ALTER TABLE crawl_run ADD COLUMN worker_id TEXT;");
    if (!col_exists(h, "crawl_run", "heartbeat_at"))
        exec(h, "ALTER TABLE crawl_run ADD COLUMN heartbeat_at INTEGER NOT NULL DEFAULT 0;");
    /* v11: evidence & knowledge architecture. */
    if (exec(h,
        "CREATE TABLE IF NOT EXISTS page_snapshot("
        " id INTEGER PRIMARY KEY, page_id INTEGER NOT NULL,"
        " fetched_at INTEGER NOT NULL, content_hash TEXT,"
        " extraction_version INTEGER NOT NULL DEFAULT 1, note TEXT);") != 0 ||
        exec(h,
        "CREATE TABLE IF NOT EXISTS claim("
        " id INTEGER PRIMARY KEY, page_id INTEGER NOT NULL, passage_id INTEGER,"
        " fingerprint TEXT NOT NULL, text TEXT NOT NULL, ordinal INTEGER NOT NULL DEFAULT 0,"
        " extraction_version INTEGER NOT NULL DEFAULT 1, created_at INTEGER NOT NULL,"
        " UNIQUE(page_id, passage_id, fingerprint));") != 0 ||
        exec(h,
        "CREATE TABLE IF NOT EXISTS evidence("
        " id INTEGER PRIMARY KEY, claim_id INTEGER NOT NULL, relation TEXT NOT NULL,"
        " target_claim_id INTEGER, source_id INTEGER, weight REAL NOT NULL DEFAULT 1.0,"
        " created_at INTEGER NOT NULL);") != 0 ||
        exec(h,
        "CREATE TABLE IF NOT EXISTS source_citation("
        " src_id INTEGER NOT NULL, cites_id INTEGER NOT NULL,"
        " PRIMARY KEY(src_id, cites_id));") != 0) {
        exec(h, "ROLLBACK;");
        return -1;
    }
    if (!col_exists(h, "source", "publisher"))
        exec(h, "ALTER TABLE source ADD COLUMN publisher TEXT;");
    if (!col_exists(h, "source", "ownership_group"))
        exec(h, "ALTER TABLE source ADD COLUMN ownership_group TEXT;");
    if (!col_exists(h, "source", "original_url"))
        exec(h, "ALTER TABLE source ADD COLUMN original_url TEXT;");
    /* page extraction version (corpus revision key component). */
    if (table_exists(h, "page") && !col_exists(h, "page", "extraction_version"))
        exec(h, "ALTER TABLE page ADD COLUMN extraction_version INTEGER NOT NULL DEFAULT 1;");
    /* host_lease (cross-process host politeness). */
    exec(h, "CREATE TABLE IF NOT EXISTS host_lease("
            " host TEXT NOT NULL, owner TEXT NOT NULL, lease_until INTEGER NOT NULL,"
            " last_request_at INTEGER NOT NULL DEFAULT 0, created_at INTEGER NOT NULL,"
            " PRIMARY KEY(host, owner));");
    if (table_exists(h, "host_lease") && !col_exists(h, "host_lease", "last_request_at"))
        exec(h, "ALTER TABLE host_lease ADD COLUMN last_request_at INTEGER NOT NULL DEFAULT 0;");
    /* job (durable agent capability jobs). */
    exec(h, "CREATE TABLE IF NOT EXISTS job("
            " id INTEGER PRIMARY KEY, job_id TEXT NOT NULL UNIQUE, operation TEXT NOT NULL,"
            " input TEXT, policy TEXT, budget TEXT, status TEXT NOT NULL DEFAULT 'pending',"
             " owner TEXT, created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL,"
             " result TEXT, error TEXT, idempotency_key TEXT);");
    if (table_exists(h, "job") && !col_exists(h, "job", "idempotency_key"))
        exec(h, "ALTER TABLE job ADD COLUMN idempotency_key TEXT;");
    exec(h, "UPDATE meta SET value='11' WHERE key='schema_version';");
    if (exec(h, "COMMIT;") != 0) { exec(h, "ROLLBACK;"); return -1; }
    return 0;
}

/* ---- frontier ---- */

int frontier_enqueue_scoped(ms_db_t *db, const char *url, int depth, double priority,
                            const char *scope, const char *value) {
    if (!db || !url) return -1;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "INSERT OR IGNORE INTO frontier(url,depth,priority,state,attempts,enqueued_at,updated_at,scope,scope_value)"
        " VALUES(?,?,?,0,0,?,?,?,?)", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, url, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 2, depth);
    sqlite3_bind_double(st, 3, priority);
    sqlite3_bind_int64(st, 4, now);
    sqlite3_bind_int64(st, 5, now);
    sqlite3_bind_text(st, 6, (scope && scope[0]) ? scope : "external", -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 7, value ? value : "", -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(db->h) > 0 ? 1 : 0;
}

int frontier_enqueue(ms_db_t *db, const char *url, int depth, double priority) {
    return frontier_enqueue_scoped(db, url, depth, priority, "external", NULL);
}

int frontier_pop_batch(ms_db_t *db, char urls[][1024], int depths[],
                       char scope_out[][16], char value_out[][256],
                       const char *owner, int max) {
    if (!db || !urls || max <= 0) return 0;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    long long lease = now + 300;
    const char *ow = (owner && owner[0]) ? owner : "anon";
    /* Atomic claim: SELECT pending + mark active inside one write transaction so
       two processes cannot claim the same row. The claim takes a durable lease. */
    if (exec(db->h, "BEGIN IMMEDIATE;") != 0) return 0;
    if (sqlite3_prepare_v2(db->h,
        "SELECT id,url,depth,scope,scope_value FROM frontier WHERE state=0"
        " ORDER BY depth ASC, priority DESC, enqueued_at ASC LIMIT ?",
        -1, &st, NULL) != SQLITE_OK) { exec(db->h, "ROLLBACK;"); return 0; }
    sqlite3_bind_int(st, 1, max);
    int n = 0;
    while (n < max && sqlite3_step(st) == SQLITE_ROW) {
        long long id = sqlite3_column_int64(st, 0);
        const char *u = (const char *)sqlite3_column_text(st, 1);
        int d = sqlite3_column_int(st, 2);
        const char *sc = (const char *)sqlite3_column_text(st, 3);
        const char *vl = (const char *)sqlite3_column_text(st, 4);
        snprintf(urls[n], 1024, "%s", u ? u : "");
        if (depths) depths[n] = d;
        if (scope_out) snprintf(scope_out[n], 16, "%s", sc ? sc : "external");
        if (value_out) snprintf(value_out[n], 256, "%s", vl ? vl : "");
        sqlite3_stmt *u2 = NULL;
        if (sqlite3_prepare_v2(db->h,
            "UPDATE frontier SET state=1,owner=?,lease_until=?,updated_at=? WHERE id=?",
            -1, &u2, NULL) == SQLITE_OK) {
            sqlite3_bind_text(u2, 1, ow, -1, SQLITE_STATIC);
            sqlite3_bind_int64(u2, 2, lease);
            sqlite3_bind_int64(u2, 3, now);
            sqlite3_bind_int64(u2, 4, id);
            sqlite3_step(u2);
            sqlite3_finalize(u2);
        }
        n++;
    }
    sqlite3_finalize(st);
    exec(db->h, "COMMIT;");
    return n;
}

int frontier_touch(ms_db_t *db, const char *url, const char *owner) {
    if (!db || !url || !owner) return -1;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "UPDATE frontier SET lease_until=?,updated_at=? WHERE url=? AND owner=? AND state=1",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, now + 300);
    sqlite3_bind_int64(st, 2, now);
    sqlite3_bind_text(st, 3, url, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 4, owner, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(db->h);
}

int frontier_attempts(ms_db_t *db, const char *url) {
    if (!db || !url) return 0;
    sqlite3_stmt *st = NULL;
    int a = 0;
    if (sqlite3_prepare_v2(db->h, "SELECT attempts FROM frontier WHERE url=?",
                           -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, url, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) a = sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    return a;
}

int frontier_set_state(ms_db_t *db, const char *url, int state, const char *err,
                       const char *owner) {
    if (!db || !url) return -1;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    /* Owner-guarded: only a row this owner still holds is transitioned. On
       success (state=2) the attempt counter resets; on failure (state=3) it
       increments. Terminal states release the lease. */
    if (sqlite3_prepare_v2(db->h,
        "UPDATE frontier SET state=?1, last_error=?2, updated_at=?3,"
        " owner=NULL, lease_until=0,"
        " attempts=CASE ?4 WHEN 1 THEN attempts+1 WHEN -1 THEN 0 ELSE attempts END"
        " WHERE url=?5 AND owner=?6",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(st, 1, state);
    sqlite3_bind_text(st, 2, err ? err : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 3, now);
    sqlite3_bind_int(st, 4, state == 3 ? 1 : (state == 2 ? -1 : 0));
    sqlite3_bind_text(st, 5, url, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 6, owner ? owner : "", -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(db->h);
}

int frontier_release_owned(ms_db_t *db, const char *owner) {
    if (!db || !owner) return -1;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "UPDATE frontier SET state=0,owner=NULL,lease_until=0,updated_at=? "
        "WHERE state=1 AND owner=?",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, now);
    sqlite3_bind_text(st, 2, owner, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(db->h);
}

int frontier_reset_active(ms_db_t *db) {
    if (!db) return -1;
    sqlite3_stmt *st = NULL;
    /* Reclaim only expired leases; never reset a live worker's fresh claims. */
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "UPDATE frontier SET state=0,owner=NULL,lease_until=0,updated_at=? "
        "WHERE state=1 AND lease_until < ?",
        -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(st, 1, now);
    sqlite3_bind_int64(st, 2, now);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(db->h);
}

int frontier_set_next_crawl(ms_db_t *db, const char *url, long long next_at) {
    if (!db || !url) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h,
        "UPDATE frontier SET next_crawl_at=?1, updated_at=?2 WHERE url=?3",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, next_at);
    sqlite3_bind_int64(st, 2, (long long)time(NULL));
    sqlite3_bind_text(st, 3, url, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? 0 : -1;
}

int frontier_enqueue_due(ms_db_t *db) {
    if (!db) return -1;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "UPDATE frontier SET state=0, updated_at=?1 "
        "WHERE state IN (2,3) AND next_crawl_at>0 AND next_crawl_at<=?1",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, now);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(db->h);
}

int frontier_count_state(ms_db_t *db, int state) {
    if (!db) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h,
        "SELECT COUNT(*) FROM frontier WHERE state=?", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(st, 1, state);
    int c = -1;
    if (sqlite3_step(st) == SQLITE_ROW) c = sqlite3_column_int(st, 0);
    sqlite3_finalize(st);
    return c;
}

/* ---- per-host politeness ---- */

int host_state_get(ms_db_t *db, const char *host, int *delay_ms,
                   long long *last_request, int *in_flight) {
    if (!db || !host) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h,
        "SELECT crawl_delay_ms,last_request_at,in_flight FROM crawl_host_state WHERE host=?",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, host, -1, SQLITE_STATIC);
    int found = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        if (delay_ms) *delay_ms = sqlite3_column_int(st, 0);
        if (last_request) *last_request = sqlite3_column_int64(st, 1);
        if (in_flight) *in_flight = sqlite3_column_int(st, 2);
        found = 1;
    }
    sqlite3_finalize(st);
    return found ? 0 : 1;
}

int host_state_set(ms_db_t *db, const char *host, int delay_ms,
                   long long last_request, int in_flight) {
    if (!db || !host) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h,
        "UPDATE crawl_host_state SET crawl_delay_ms=?,last_request_at=?,in_flight=? WHERE host=?",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(st, 1, delay_ms);
    sqlite3_bind_int64(st, 2, last_request);
    sqlite3_bind_int(st, 3, in_flight);
    sqlite3_bind_text(st, 4, host, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc == SQLITE_DONE && sqlite3_changes(db->h) > 0) return 0;
    if (sqlite3_prepare_v2(db->h,
        "INSERT INTO crawl_host_state(host,crawl_delay_ms,last_request_at,in_flight)"
        " VALUES(?,?,?,?)", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, host, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 2, delay_ms);
    sqlite3_bind_int64(st, 3, last_request);
    sqlite3_bind_int(st, 4, in_flight);
    rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? 0 : -1;
}

int host_state_reset_stale(ms_db_t *db) {
    if (!db) return -1;
    sqlite3_stmt *st = NULL;
    long long cutoff = (long long)time(NULL) - 300;
    if (sqlite3_prepare_v2(db->h,
        "UPDATE crawl_host_state SET in_flight=0 WHERE in_flight>0 AND last_request_at < ?",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, cutoff);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(db->h);
}

int host_lease_acquire(ms_db_t *db, const char *host, const char *owner,
                       int delay_ms, long long *out_last_request) {
    if (!db || !host || !owner) return -1;
    if (delay_ms <= 0) delay_ms = 1000;
    long long now = (long long)time(NULL) * 1000;
    long long delay_ms_ll = (long long)delay_ms;
    if (exec(db->h, "BEGIN IMMEDIATE;") != 0) return -1;
    /* Reclaim expired leases. */
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "DELETE FROM host_lease WHERE host=? AND lease_until < ?",
                           -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, host, -1, SQLITE_STATIC);
        sqlite3_bind_int64(st, 2, now);
        sqlite3_step(st); sqlite3_finalize(st);
    }
    /* Check for any live lease held by another owner. */
    int blocked = 0; long long last_req = 0;
    if (sqlite3_prepare_v2(db->h, "SELECT owner,last_request_at,lease_until FROM host_lease WHERE host=?",
                           -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, host, -1, SQLITE_STATIC);
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char *o = (const char *)sqlite3_column_text(st, 0);
            long long lr = sqlite3_column_int64(st, 1);
            if (!o || strcmp(o, owner) != 0) { blocked = 1; }
            if (lr > last_req) last_req = lr;
        }
        sqlite3_finalize(st);
    }
    int acquired = 0;
    if (!blocked) {
        /* Delay enforcement: must wait delay_ms since last request. */
        if (now - last_req >= delay_ms_ll) {
            /* Upsert our lease. */
            sqlite3_stmt *ins = NULL;
            if (sqlite3_prepare_v2(db->h,
                "INSERT INTO host_lease(host,owner,lease_until,last_request_at,created_at) "
                "VALUES(?,?,?,?,?) ON CONFLICT(host,owner) DO UPDATE SET "
                "lease_until=excluded.lease_until,last_request_at=excluded.last_request_at",
                -1, &ins, NULL) == SQLITE_OK) {
                sqlite3_bind_text(ins, 1, host, -1, SQLITE_STATIC);
                sqlite3_bind_text(ins, 2, owner, -1, SQLITE_STATIC);
                sqlite3_bind_int64(ins, 3, now + delay_ms_ll);
                sqlite3_bind_int64(ins, 4, now);
                sqlite3_bind_int64(ins, 5, now);
                if (sqlite3_step(ins) == SQLITE_DONE) acquired = 1;
                sqlite3_finalize(ins);
            }
        }
    }
    if (acquired) {
        if (out_last_request) *out_last_request = last_req;
    }
    if (exec(db->h, "COMMIT;") != 0) { exec(db->h, "ROLLBACK;"); return -1; }
    return acquired ? 1 : 0;
}

int host_lease_release(ms_db_t *db, const char *host, const char *owner) {
    if (!db || !host || !owner) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h, "DELETE FROM host_lease WHERE host=? AND owner=?",
                           -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, host, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, owner, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(db->h);
}

int robots_cache_get(ms_db_t *db, const char *host, char *body, size_t cap,
                     long long *fetched_at) {
    if (!db || !host || !body || cap == 0) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h,
        "SELECT body,fetched_at FROM robots_cache WHERE host=?", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(st, 1, host, -1, SQLITE_STATIC);
    int found = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        const char *b = (const char *)sqlite3_column_text(st, 0);
        snprintf(body, cap, "%s", b ? b : "");
        if (fetched_at) *fetched_at = sqlite3_column_int64(st, 1);
        found = 1;
    }
    sqlite3_finalize(st);
    return found ? 1 : 0;
}

int robots_cache_put(ms_db_t *db, const char *host, const char *body) {
    if (!db || !host) return -1;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "INSERT OR REPLACE INTO robots_cache(host,body,fetched_at) VALUES(?,?,?)",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, host, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, body ? body : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 3, now);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? 0 : -1;
}

/* ---- crawl graph ---- */

int edge_add(ms_db_t *db, const char *src_url, const char *dst_url) {
    if (!db || !src_url || !dst_url) return -1;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "INSERT OR IGNORE INTO edge(src_url,dst_url,first_seen) VALUES(?,?,?)",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, src_url, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, dst_url, -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 3, now);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(db->h) > 0 ? 1 : 0;
}

/* ---- crawl runs ---- */

int crawl_run_start(ms_db_t *db, const char *seed, long long *out_id) {
    if (!db) return -1;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "INSERT INTO crawl_run(seed,started_at,status) VALUES(?,?, 'running')",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, seed ? seed : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 2, now);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    if (out_id) *out_id = sqlite3_last_insert_rowid(db->h);
    return 0;
}

int crawl_run_finish(ms_db_t *db, long long id, int pages, int added,
                     const char *status) {
    if (!db || id <= 0) return -1;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "UPDATE crawl_run SET finished_at=?,pages=?,added=?,status=? WHERE id=?",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, now);
    sqlite3_bind_int(st, 2, pages);
    sqlite3_bind_int(st, 3, added);
    sqlite3_bind_text(st, 4, status ? status : "done", -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 5, id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? 0 : -1;
}

int crawl_run_mark_interrupted(ms_db_t *db) {
    if (!db) return -1;
    sqlite3_stmt *st = NULL;
    long long cutoff = (long long)time(NULL) - 300;
    if (sqlite3_prepare_v2(db->h,
        "UPDATE crawl_run SET status='interrupted',finished_at=? "
        "WHERE status='running' AND COALESCE(NULLIF(heartbeat_at,0), started_at) < ?",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, (long long)time(NULL));
    sqlite3_bind_int64(st, 2, cutoff);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(db->h);
}

/* ---- evidence & knowledge (v11) ---- */

int page_snapshot_insert(sqlite3 *db, long long page_id, const char *content_hash,
                         int extraction_version, const char *note) {
    if (!db || page_id <= 0) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db,
        "INSERT INTO page_snapshot(page_id,fetched_at,content_hash,extraction_version,note)"
        " VALUES(?,?,?,?,?)", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, page_id);
    sqlite3_bind_int64(st, 2, (long long)time(NULL));
    sqlite3_bind_text(st, 3, content_hash ? content_hash : "", -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 4, extraction_version);
    sqlite3_bind_text(st, 5, note ? note : "", -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? (int)sqlite3_last_insert_rowid(db) : -1;
}

int page_snapshot_count(sqlite3 *db, long long page_id) {
    if (!db || page_id <= 0) return -1;
    sqlite3_stmt *st = NULL;
    int n = 0;
    if (sqlite3_prepare_v2(db, "SELECT COUNT(*) FROM page_snapshot WHERE page_id=?",
                           -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, page_id);
        if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int(st, 0);
        sqlite3_finalize(st);
    }
    return n;
}

int page_snapshot_hash_at(sqlite3 *db, long long page_id, int index, char *out, size_t cap) {
    if (!db || page_id <= 0 || !out || cap == 0) return -1;
    out[0] = 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db,
        "SELECT content_hash FROM page_snapshot WHERE page_id=? ORDER BY id DESC LIMIT 1 OFFSET ?",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, page_id);
    sqlite3_bind_int(st, 2, index < 0 ? 0 : index);
    int rc = -1;
    if (sqlite3_step(st) == SQLITE_ROW) {
        const char *h = (const char *)sqlite3_column_text(st, 0);
        if (h) { snprintf(out, cap, "%s", h); rc = 0; }
    }
    sqlite3_finalize(st);
    return rc;
}
int evidence_link(sqlite3 *db, long long claim_id, const char *relation,
                  long long target_claim_id, long long source_id, double weight) {
    if (!db || claim_id <= 0 || !relation) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db,
        "INSERT INTO evidence(claim_id,relation,target_claim_id,source_id,weight,created_at)"
        " VALUES(?,?,?,?,?,?)", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, claim_id);
    sqlite3_bind_text(st, 2, relation, -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 3, target_claim_id);
    sqlite3_bind_int64(st, 4, source_id);
    sqlite3_bind_double(st, 5, weight);
    sqlite3_bind_int64(st, 6, (long long)time(NULL));
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? (int)sqlite3_last_insert_rowid(db) : -1;
}

int source_set_lineage(sqlite3 *db, long long source_id, const char *publisher,
                       const char *ownership_group, const char *original_url) {
    if (!db || source_id <= 0) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db,
        "UPDATE source SET publisher=?,ownership_group=?,original_url=? WHERE id=?",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, publisher ? publisher : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, ownership_group ? ownership_group : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 3, original_url ? original_url : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 4, source_id);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? sqlite3_changes(db) : -1;
}

/* ---- source registry (v6) ---- */

static int ci_contains(const char *hay, const char *needle) {
    if (!hay || !*needle) return 0;
    for (; *hay; hay++) {
        size_t i = 0;
        while (hay[i] && needle[i] &&
               tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (!needle[i]) return 1;
    }
    return 0;
}

static double cheap_score(const char *query, const char *text) {
    if (!query || !*query || !text) return 0.0;
    int total = 0, hit = 0;
    const char *p = query;
    while (*p) {
        while (*p && !isalnum((unsigned char)*p)) p++;
        if (!*p) break;
        const char *s = p;
        while (*p && isalnum((unsigned char)*p)) p++;
        size_t l = (size_t)(p - s);
        if (l < 2) continue;
        char tok[64];
        if (l >= sizeof tok) l = sizeof tok - 1;
        memcpy(tok, s, l);
        tok[l] = 0;
        total++;
        if (ci_contains(text, tok)) hit++;
    }
    return total ? (double)hit / (double)total : 0.0;
}

static void registry_row(sqlite3_stmt *st, source_registry_t *o, const char *query) {
    memset(o, 0, sizeof *o);
    const char *u = (const char *)sqlite3_column_text(st, 0);
    const char *h = (const char *)sqlite3_column_text(st, 1);
    const char *t = (const char *)sqlite3_column_text(st, 2);
    const char *d = (const char *)sqlite3_column_text(st, 3);
    const char *k = (const char *)sqlite3_column_text(st, 4);
    const char *a = (const char *)sqlite3_column_text(st, 5);
    snprintf(o->url, sizeof o->url, "%s", u ? u : "");
    snprintf(o->host, sizeof o->host, "%s", h ? h : "");
    snprintf(o->title, sizeof o->title, "%s", t ? t : "");
    char snip[1024];
    snprintf(snip, sizeof snip, "%s %s %s", d ? d : "", k ? k : "", a ? a : "");
    snprintf(o->snippet, sizeof o->snippet, "%s", snip);
    o->relevance = cheap_score(query, snip);
    o->scraped = sqlite3_column_int(st, 6);
    const char *ss = (const char *)sqlite3_column_text(st, 7);
    snprintf(o->scrape_status, sizeof o->scrape_status, "%s", ss ? ss : "");
}

int registry_upsert(ms_db_t *db, const char *url, const char *host,
                    const char *title, const char *description,
                    const char *keywords, const char *anchor,
                    const char *via, int depth) {
    if (!db || !url) return -1;
    sqlite3_stmt *st = NULL;
    /* skip if already scraped (present in link) */
    if (sqlite3_prepare_v2(db->h, "SELECT 1 FROM link WHERE canonical_url=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, url, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) { sqlite3_finalize(st); return 0; }
        sqlite3_finalize(st);
    }
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "UPDATE source_registry SET title=COALESCE(?,title), description=COALESCE(?,description),"
        " keywords=COALESCE(?,keywords), anchor_text=COALESCE(?,anchor_text), last_seen=? WHERE url=?",
        -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, title, -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 2, description, -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 3, keywords, -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 4, anchor, -1, SQLITE_STATIC);
        sqlite3_bind_int64(st, 5, now);
        sqlite3_bind_text(st, 6, url, -1, SQLITE_STATIC);
        sqlite3_step(st);
        sqlite3_finalize(st);
        if (sqlite3_changes(db->h) > 0) return 1;
    }
    if (sqlite3_prepare_v2(db->h,
        "INSERT INTO source_registry(url,host,title,description,keywords,anchor_text,"
        " discovered_via,depth,relevance_score,scraped,scrape_status,first_seen,last_seen)"
        " VALUES(?,?,?,?,?,?,?,?,0,0,'',?,?)", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, url, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, host ? host : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 3, title ? title : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 4, description ? description : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 5, keywords ? keywords : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 6, anchor ? anchor : "", -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 7, via ? via : "discovery", -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 8, depth);
    sqlite3_bind_int64(st, 9, now);
    sqlite3_bind_int64(st, 10, now);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? 1 : -1;
}

int registry_mark_scraped(ms_db_t *db, const char *url, const char *status) {
    if (!db || !url) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db->h,
        "UPDATE source_registry SET scraped=1, scrape_status=? WHERE url=?", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_text(st, 1, status ? status : "ok", -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, url, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    if (sqlite3_changes(db->h) > 0) return 0;
    /* row missing: insert a minimal scraped row */
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "INSERT OR IGNORE INTO source_registry(url,host,discovered_via,scraped,scrape_status,first_seen,last_seen)"
        " VALUES(?,?,'crawl',1,?,?,?)", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, url, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 2, "", -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 3, status ? status : "ok", -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 4, now);
    sqlite3_bind_int64(st, 5, now);
    rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? 0 : -1;
}

int registry_candidates(ms_db_t *db, const char *query, int limit,
                        source_registry_t *out, int max) {
    if (!db || !out || limit <= 0 || max <= 0) return 0;
    if (limit > max) limit = max;
    sqlite3_stmt *st = NULL;
    const char *sql =
        "SELECT url,host,title,description,keywords,anchor_text,scraped,scrape_status"
        " FROM source_registry WHERE scraped=0"
        " ORDER BY relevance_score DESC, last_seen DESC LIMIT ?";
    if (sqlite3_prepare_v2(db->h, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(st, 1, limit);
    int n = 0;
    while (n < limit && sqlite3_step(st) == SQLITE_ROW) { registry_row(st, &out[n], query); n++; }
    sqlite3_finalize(st);
    return n;
}

int registry_top(ms_db_t *db, const char *query, int n,
                 source_registry_t *out, int max) {
    if (!db || !out || n <= 0 || max <= 0) return 0;
    if (n > max) n = max;
    sqlite3_stmt *st = NULL;
    const char *sql =
        "SELECT url,host,title,description,keywords,anchor_text,scraped,scrape_status"
        " FROM source_registry ORDER BY relevance_score DESC, last_seen DESC LIMIT ?";
    if (sqlite3_prepare_v2(db->h, sql, -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(st, 1, n);
    int c = 0;
    while (c < n && sqlite3_step(st) == SQLITE_ROW) { registry_row(st, &out[c], query); c++; }
    sqlite3_finalize(st);
    return c;
}