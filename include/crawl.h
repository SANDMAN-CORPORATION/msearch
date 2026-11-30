#ifndef MSEARCH_CRAWL_H
#define MSEARCH_CRAWL_H
#include <stddef.h>

typedef void (*crawl_progress_fn)(int added, int skipped, int total, void *ctx);

/* Crawl a site (same-host BFS) into the corpus. Returns 0 on success. */
int crawl_site(const char *seed, int max_depth, int max_pages, const char *dataset,
               crawl_progress_fn on_progress, void *ctx, volatile int *cancel);

#endif