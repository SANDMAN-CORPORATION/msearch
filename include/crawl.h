#ifndef MSEARCH_CRAWL_H
#define MSEARCH_CRAWL_H
#include <stddef.h>

typedef void (*crawl_progress_fn)(int added, int skipped, int total, void *ctx);

/* Rich progress (v5). Filled by the dispatcher; safe to read from the callback. */
typedef struct {
    int    added;
    int    skipped;
    int    total;
    int    in_flight;
    int    active_hosts;
    double pages_per_sec;
    const char *current_url;
} crawl_progress_t;

typedef void (*crawl_progress_fn2)(const crawl_progress_t *p, void *ctx);

/* Crawler configuration. Zero/empty fields fall back to env/defaults. */
typedef struct {
    int         max_depth;      /* default 4 (MSEARCH_CRAWL_DEPTH) */
    int         max_pages;      /* default 500 (MSEARCH_CRAWL_MAX_PAGES) */
    int         workers;        /* default 6 (MSEARCH_CRAWL_WORKERS) */
    int         delay_ms;       /* per-host min delay; default 1000 (MSEARCH_CRAWL_DELAY_MS) */
    size_t      raw_max;        /* raw body cap; default 4MB (MSEARCH_RAW_MAX_BYTES) */
    int         allow_external; /* cross-host crawling */
    int         skip_near_dup;  /* skip enqueue of near-duplicate URLs */
    const char *scope;          /* "host" (default) or "domain" (eTLD+1) */
    int         max_seconds;    /* run time budget; 0 = unlimited (MSEARCH_CRAWL_MAX_SECONDS) */
    long long   max_bytes;      /* run byte budget; 0 = unlimited (MSEARCH_CRAWL_MAX_BYTES) */
} crawl_cfg_t;

/* Crawl a site (scope-limited BFS) into the corpus. Returns 0 on success. */
int crawl_site(const char *seed, int max_depth, int max_pages, const char *dataset,
               crawl_progress_fn on_progress, void *ctx, volatile int *cancel);

/* Full-featured entry point (config + rich progress). */
int crawl_site_ex(const char *seed, const crawl_cfg_t *cfg,
                  crawl_progress_fn2 on_progress, void *ctx,
                  volatile int *cancel);

/* Process whatever is already in the frontier (no seed enqueue). Used by the
   background worker and `msearch crawl --resume`. */
int crawl_drain(const crawl_cfg_t *cfg, crawl_progress_fn2 on_progress, void *ctx,
                volatile int *cancel);

#endif