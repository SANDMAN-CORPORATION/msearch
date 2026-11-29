#ifndef MSEARCH_DB_H
#define MSEARCH_DB_H
#include <stddef.h>
#include <stdint.h>

/* Forward declaration matches the tag SQLite's own sqlite3.h defines:
   typedef struct sqlite3 sqlite3;
   This keeps db.h free of <sqlite3.h> for callers that only need
   the ms_db_t abstraction. */
typedef struct sqlite3 sqlite3;

typedef struct ms_db ms_db_t;

int  db_memory_init(const char *path);
int  db_session_open(ms_db_t **db, const char *memory_path, int *memory_ok);
void db_close(ms_db_t *db);

int  db_memory_attached(ms_db_t *db);

/* Access to the underlying handle. Used by providers that need to
   query mem.* directly (currently only search_local). Do not use
   from agent/rank/query code; those go through the db_* API. */
sqlite3 *db_handle(ms_db_t *db);

int  db_insert_turn(ms_db_t *, int seq, const char *role,
                    const char *content, int64_t *out_id);
int  db_insert_query(ms_db_t *, int64_t turn_id, const char *perspective,
                     const char *text, int64_t *out_id);
int  db_find_query(ms_db_t *, int64_t turn_id, const char *perspective,
                   int64_t *out_id);
int  db_insert_search_result(ms_db_t *, int64_t query_id,
                             const char *provider, int provider_rank,
                             int64_t memory_link_id,
                             const char *canonical_url,
                             const char *title, const char *snippet,
                             long long published_at,
                             double rank_score, int64_t *out_id);

int  db_lookup_link(ms_db_t *, const char *canonical_url, int64_t *link_id);
int  db_lookup_authority(ms_db_t *, const char *canonical_url,
                         double *authority, int *blocked);

int db_corpus_tables_present(ms_db_t *db);

/* M2 acquisition (corpus opened read-write as main). */
typedef struct {
    const char *canonical_url;      /* entry link (canonical) */
    const char *final_url;          /* final URL after redirects */
    const char *title;              /* nullable */
    int         status_code;
    const char *content_type;       /* nullable */
    long long   bytes;
    const char *content_hash;       /* FNV-1a hex of raw body */
    const char *host;               /* normalized host */
    const char *path_key;           /* first path segment (source grouping) */
    const char *const *passages;    /* passage texts */
    size_t      passage_count;
} corpus_page_t;

int  db_corpus_open_rw(const char *path, ms_db_t **out);
/* Returns 0 on success, 1 on duplicate canonical URL (no-op), -1 on error. */
int  db_acquire_page(ms_db_t *db, const corpus_page_t *page, int64_t *out_page_id);
int  db_corpus_integrity_check(ms_db_t *db);

#endif