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
    /* Capability-based storage (v5). raw_body may be NULL when omitted (capped). */
    const void *raw_body;           /* raw bytes (capped) or NULL */
    size_t      raw_len;
    int         parse_status;       /* 0=ok, 1=unsupported, 2=binary, 3=error */
    const char *parse_note;         /* nullable human note */
} corpus_page_t;

int  db_corpus_open_rw(const char *path, ms_db_t **out);
/* Like db_corpus_open_rw but fails (does not create) when create_if_missing is 0. */
int  db_corpus_open_rw_ex(const char *path, ms_db_t **out, int create_if_missing);
/* Returns 0 on success, 1 on duplicate canonical URL (no-op), -1 on error. */
int  db_acquire_page(ms_db_t *db, const corpus_page_t *page, int64_t *out_page_id);
/* Historical snapshot accessors. */
int  page_snapshot_count(sqlite3 *db, long long page_id);
int  page_snapshot_hash_at(sqlite3 *db, long long page_id, int index, char *out, size_t cap);
int  db_corpus_integrity_check(ms_db_t *db);

/* ---- schema migration (v4 -> v5): frontier, host state, runs, robots, edges ---- */
int  db_migrate(sqlite3 *h);

/* ---- meta key/value accessors ---- */
int  meta_get(sqlite3 *h, const char *key, char *out, size_t cap);
int  meta_set(sqlite3 *h, const char *key, const char *val);

/* ---- crawl frontier ---- */
/* Insert a pending URL. Returns 1 if newly inserted, 0 if already known, -1 on error.
   `scope`/`value` persist the entry's crawl scope ("external"|"host"|"domain"). */
int  frontier_enqueue_scoped(ms_db_t *db, const char *url, int depth, double priority,
                             const char *scope, const char *value);
/* Backwards-compatible wrapper: scope defaults to "external". */
int  frontier_enqueue(ms_db_t *db, const char *url, int depth, double priority);
/* Pop up to max pending URLs (oldest first), mark them active, and copy each
   entry's scope/value. `owner` takes a durable lease on each claimed row.
   Returns count. */
int  frontier_pop_batch(ms_db_t *db, char urls[][1024], int depths[],
                        char scope_out[][16], char value_out[][256],
                        const char *owner, int max);
/* Renew the lease on a row this owner still holds. Returns rows affected (0 = lost). */
int  frontier_touch(ms_db_t *db, const char *url, const char *owner);
/* Set a URL's state (0=pending,1=active,2=done,3=failed,4=skipped). Owner-guarded:
   only a row still owned by `owner` is updated. Returns rows changed. */
int  frontier_set_state(ms_db_t *db, const char *url, int state, const char *err,
                        const char *owner);
/* Attempts counter for a URL (for retry backoff). */
int  frontier_attempts(ms_db_t *db, const char *url);
/* Reset stale active -> pending (lease expired). Returns rows changed. */
int  frontier_reset_active(ms_db_t *db);
/* Return rows still held by `owner` to pending (clean shutdown). Returns rows changed. */
int  frontier_release_owned(ms_db_t *db, const char *owner);
/* Count URLs in a given state. */
int frontier_count_state(ms_db_t *db, int state);
/* Set the next crawl time (epoch seconds) for a URL (freshness scheduling). */
int frontier_set_next_crawl(ms_db_t *db, const char *url, long long next_at);
/* Re-enqueue done URLs whose next_crawl_at is due (freshness scheduler). Returns count. */
int frontier_enqueue_due(ms_db_t *db);

/* ---- per-host politeness state ---- */
int  host_state_get(ms_db_t *db, const char *host, int *delay_ms,
                    long long *last_request, int *in_flight);
int  host_state_set(ms_db_t *db, const char *host, int delay_ms,
                    long long last_request, int in_flight);
/* Reset stale in-flight counters (crash left them > 0). Returns rows changed. */
int  host_state_reset_stale(ms_db_t *db);
/* Cross-process host lease (atomic reservation). Returns 1 acquired, 0 denied, -1 error. */
int  host_lease_acquire(ms_db_t *db, const char *host, const char *owner,
                       int delay_ms, long long *out_last_request);
int  host_lease_release(ms_db_t *db, const char *host, const char *owner);

/* ---- robots cache ---- */
/* Returns 1 if a cached body was copied, 0 if absent, -1 on error. */
int  robots_cache_get(ms_db_t *db, const char *host, char *body, size_t cap,
                      long long *fetched_at);
int  robots_cache_put(ms_db_t *db, const char *host, const char *body);

/* ---- crawl graph ---- */
/* Insert an edge. Returns 1 if newly inserted, 0 if it existed, -1 on error. */
int  edge_add(ms_db_t *db, const char *src_url, const char *dst_url);

/* ---- crawl runs ---- */
int  crawl_run_start(ms_db_t *db, const char *seed, long long *out_id);
int  crawl_run_finish(ms_db_t *db, long long id, int pages, int added,
                      const char *status);
/* Mark leftover 'running' runs (older than the lease window) as 'interrupted'. */
int  crawl_run_mark_interrupted(ms_db_t *db);

/* ---- source registry (v6) ---- */
typedef struct {
    char url[1024];
    char host[256];
    char title[512];
    char snippet[1024];     /* description + keywords + anchor, for scoring */
    double relevance;       /* on-the-fly query relevance */
    int  scraped;
    char scrape_status[32];
} source_registry_t;

/* Upsert a discovered/scraped URL. Skips if url already in `link` (scraped).
   Returns 1 if inserted/updated, 0 if skipped, -1 on error. */
int  registry_upsert(ms_db_t *db, const char *url, const char *host,
                     const char *title, const char *description,
                     const char *keywords, const char *anchor,
                     const char *via, int depth);
/* Mark a registry URL as scraped (called after db_acquire_page success). */
int  registry_mark_scraped(ms_db_t *db, const char *url, const char *status);
/* Top `limit` unscraped candidates, cheap-scored by the discovery score. */
int  registry_candidates(ms_db_t *db, const char *query, int limit,
                         source_registry_t *out, int max);
/* Top `n` registry rows by on-the-fly relevance (renderer; includes scraped). */
int  registry_top(ms_db_t *db, const char *query, int n,
                  source_registry_t *out, int max);

#endif