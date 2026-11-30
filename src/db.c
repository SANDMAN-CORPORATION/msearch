#include "db.h"
#include <sqlite3.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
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
"CREATE TABLE meta (key TEXT PRIMARY KEY, value TEXT NOT NULL);"
"CREATE TABLE domain ("
" id INTEGER PRIMARY KEY,"
" host TEXT NOT NULL UNIQUE,"
" first_seen INTEGER NOT NULL,"
" last_seen INTEGER NOT NULL);"
"CREATE TABLE source ("
" id INTEGER PRIMARY KEY,"
" domain_id INTEGER NOT NULL,"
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
"CREATE TABLE link ("
" id INTEGER PRIMARY KEY,"
" source_id INTEGER NOT NULL,"
" canonical_url TEXT NOT NULL UNIQUE,"
" first_seen INTEGER NOT NULL,"
" last_seen INTEGER NOT NULL,"
" FOREIGN KEY (source_id) REFERENCES source(id));"
"CREATE TABLE source_policy ("
" source_id INTEGER PRIMARY KEY,"
" use_for_search INTEGER NOT NULL DEFAULT 1 CHECK (use_for_search IN (0,1)),"
" use_for_crawl INTEGER NOT NULL DEFAULT 1 CHECK (use_for_crawl IN (0,1)),"
" use_for_recrawl INTEGER NOT NULL DEFAULT 0 CHECK (use_for_recrawl IN (0,1)),"
" user_weight REAL NOT NULL DEFAULT 0.0,"
" FOREIGN KEY (source_id) REFERENCES source(id));"
"CREATE TABLE page ("
" id INTEGER PRIMARY KEY,"
" link_id INTEGER NOT NULL UNIQUE,"
" final_url TEXT NOT NULL,"
" title TEXT,"
" status_code INTEGER NOT NULL,"
" content_type TEXT,"
" bytes INTEGER NOT NULL,"
" content_hash TEXT NOT NULL,"
" discovered_via TEXT NOT NULL DEFAULT 'manual'"
"   CHECK (discovered_via IN ('manual','discovered','declared','provider')),"
" fetched_at INTEGER NOT NULL,"
" FOREIGN KEY (link_id) REFERENCES link(id));"
"CREATE TABLE passage ("
" id INTEGER PRIMARY KEY,"
" page_id INTEGER NOT NULL,"
" ordinal INTEGER NOT NULL CHECK (ordinal >= 1),"
" text TEXT NOT NULL CHECK (length(text) BETWEEN 20 AND 2000),"
" text_hash TEXT NOT NULL,"
" UNIQUE(page_id, ordinal),"
" UNIQUE(page_id, text_hash),"
" FOREIGN KEY (page_id) REFERENCES page(id) ON DELETE CASCADE);"
"CREATE TABLE scenario ("
" id INTEGER PRIMARY KEY,"
" name TEXT NOT NULL UNIQUE,"
" created_at INTEGER NOT NULL);"
"CREATE TABLE source_scenario ("
" source_id INTEGER NOT NULL,"
" scenario_id INTEGER NOT NULL,"
" PRIMARY KEY (source_id, scenario_id),"
" FOREIGN KEY (source_id) REFERENCES source(id),"
" FOREIGN KEY (scenario_id) REFERENCES scenario(id));"
"CREATE TABLE cache ("
" provider TEXT NOT NULL,"
" query TEXT NOT NULL,"
" results_json TEXT NOT NULL,"
" ts INTEGER NOT NULL,"
" PRIMARY KEY (provider, query));";

int db_memory_init(const char *path) {
    sqlite3 *h = NULL;
    if (sqlite3_open(path, &h) != SQLITE_OK) { sqlite3_close(h); return -1; }
    exec(h, "PRAGMA foreign_keys=ON;");
    sqlite3_stmt *st = NULL;
    int has_meta = 0;
    if (sqlite3_prepare_v2(h,
        "SELECT name FROM sqlite_master WHERE type='table' AND name='meta'",
        -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) has_meta = 1;
        sqlite3_finalize(st);
    }
    if (!has_meta) {
        if (exec(h, "BEGIN;") != 0) { sqlite3_close(h); return -1; }
        if (exec(h, MEMORY_SCHEMA) != 0 ||
            exec(h, "INSERT INTO meta(key,value) VALUES('schema_version','4');") != 0 ||
            exec(h, "COMMIT;") != 0) {
            exec(h, "ROLLBACK;");
            sqlite3_close(h);
            return -1;
        }
        /* FTS5 contentless_delete needs SQLite 3.43+; fall back on older builds. */
        const char *fts = sqlite3_libversion_number() >= 3043000
            ? "CREATE VIRTUAL TABLE passage_fts USING fts5(text, content='', contentless_delete=1, tokenize='unicode61 tokenchars ''_-.''');"
            : "CREATE VIRTUAL TABLE passage_fts USING fts5(text, content='', tokenize='unicode61 tokenchars ''_-.''');";
        exec(h, fts);
    }
    db_migrate(h);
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
    if (db_memory_init(path) != 0) return -1;   /* bootstrap schema if missing */
    ms_db_t *d = calloc(1, sizeof *d);
    if (!d) return -1;
    if (sqlite3_open_v2(path, &d->h,
            SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL) != SQLITE_OK) {
        sqlite3_close(d->h); free(d); return -1;
    }
    exec(d->h, "PRAGMA foreign_keys=ON;");
    exec(d->h, "PRAGMA busy_timeout=2500;");
    db_migrate(d->h);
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
    if (link_id) { exec(db->h, "COMMIT"); return 1; }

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
        " content_hash,discovered_via,fetched_at,raw_body,parse_status,parse_note)"
        " VALUES(?,?,?,?,?,?,?,?,?,?,?,?)",
        -1, &st, NULL) != SQLITE_OK) { exec(db->h, "ROLLBACK"); return -1; }
    sqlite3_bind_int64(st, 1, link_id);
    sqlite3_bind_text(st, 2, page->final_url, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 3, page->title ? page->title : "", -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 4, page->status_code);
    sqlite3_bind_text(st, 5, page->content_type ? page->content_type : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 6, page->bytes);
    sqlite3_bind_text(st, 7, page->content_hash, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 8, "manual", -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 9, now);
    if (page->raw_body && page->raw_len)
        sqlite3_bind_blob(st, 10, page->raw_body, (int)page->raw_len, SQLITE_STATIC);
    else
        sqlite3_bind_null(st, 10);
    sqlite3_bind_int(st, 11, page->parse_status);
    sqlite3_bind_text(st, 12, page->parse_note ? page->parse_note : "", -1, SQLITE_STATIC);
    if (sqlite3_step(st) != SQLITE_DONE) { sqlite3_finalize(st); exec(db->h, "ROLLBACK"); return -1; }
    sqlite3_finalize(st);
    int64_t page_id = sqlite3_last_insert_rowid(db->h);

    for (size_t i = 0; i < page->passage_count; i++) {
        const char *txt = page->passages[i];
        if (!txt) continue;
        char hash[17]; fnv1a_hex(txt, hash);
        if (sqlite3_prepare_v2(db->h,
            "INSERT OR IGNORE INTO passage(page_id,ordinal,text,text_hash) VALUES(?,?,?,?)",
            -1, &st, NULL) != SQLITE_OK) { exec(db->h, "ROLLBACK"); return -1; }
        sqlite3_bind_int64(st, 1, page_id);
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
    if (out_page_id) *out_page_id = page_id;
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
        " first_seen INTEGER NOT NULL, UNIQUE(src_url,dst_url));") != 0) {
        exec(h, "ROLLBACK;");
        return -1;
    }
    if (!col_exists(h, "page", "raw_body"))
        exec(h, "ALTER TABLE page ADD COLUMN raw_body BLOB;");
    if (!col_exists(h, "page", "parse_status"))
        exec(h, "ALTER TABLE page ADD COLUMN parse_status INTEGER NOT NULL DEFAULT 0;");
    if (!col_exists(h, "page", "parse_note"))
        exec(h, "ALTER TABLE page ADD COLUMN parse_note TEXT;");
    exec(h, "UPDATE meta SET value='5' WHERE key='schema_version';");
    if (exec(h, "COMMIT;") != 0) { exec(h, "ROLLBACK;"); return -1; }
    return 0;
}

/* ---- frontier ---- */

int frontier_enqueue(ms_db_t *db, const char *url, int depth, double priority) {
    if (!db || !url) return -1;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "INSERT OR IGNORE INTO frontier(url,depth,priority,state,attempts,enqueued_at,updated_at)"
        " VALUES(?,?,?,0,0,?,?)", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_text(st, 1, url, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 2, depth);
    sqlite3_bind_double(st, 3, priority);
    sqlite3_bind_int64(st, 4, now);
    sqlite3_bind_int64(st, 5, now);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE) return -1;
    return sqlite3_changes(db->h) > 0 ? 1 : 0;
}

int frontier_pop_batch(ms_db_t *db, char urls[][1024], int depths[], int max) {
    if (!db || !urls || max <= 0) return 0;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "SELECT id,url,depth FROM frontier WHERE state=0"
        " ORDER BY depth ASC, priority DESC, enqueued_at ASC LIMIT ?",
        -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int(st, 1, max);
    int n = 0;
    while (n < max && sqlite3_step(st) == SQLITE_ROW) {
        long long id = sqlite3_column_int64(st, 0);
        const char *u = (const char *)sqlite3_column_text(st, 1);
        int d = sqlite3_column_int(st, 2);
        snprintf(urls[n], 1024, "%s", u ? u : "");
        if (depths) depths[n] = d;
        sqlite3_stmt *u2 = NULL;
        if (sqlite3_prepare_v2(db->h,
            "UPDATE frontier SET state=1,updated_at=? WHERE id=?", -1, &u2, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(u2, 1, now);
            sqlite3_bind_int64(u2, 2, id);
            sqlite3_step(u2);
            sqlite3_finalize(u2);
        }
        n++;
    }
    sqlite3_finalize(st);
    return n;
}

int frontier_set_state(ms_db_t *db, const char *url, int state, const char *err) {
    if (!db || !url) return -1;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "UPDATE frontier SET state=?1, last_error=?2, updated_at=?3,"
        " attempts=attempts+?4 WHERE url=?5",
        -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int(st, 1, state);
    sqlite3_bind_text(st, 2, err ? err : "", -1, SQLITE_STATIC);
    sqlite3_bind_int64(st, 3, now);
    sqlite3_bind_int(st, 4, state == 3 ? 1 : 0);
    sqlite3_bind_text(st, 5, url, -1, SQLITE_STATIC);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? 0 : -1;
}

int frontier_reset_active(ms_db_t *db) {
    if (!db) return -1;
    sqlite3_stmt *st = NULL;
    long long now = (long long)time(NULL);
    if (sqlite3_prepare_v2(db->h,
        "UPDATE frontier SET state=0,updated_at=? WHERE state=1", -1, &st, NULL) != SQLITE_OK)
        return -1;
    sqlite3_bind_int64(st, 1, now);
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return rc == SQLITE_DONE ? sqlite3_changes(db->h) : -1;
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

/* ---- robots cache ---- */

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