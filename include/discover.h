#ifndef MSEARCH_DISCOVER_H
#define MSEARCH_DISCOVER_H
#include "crawl.h"   /* crawl_progress_t / crawl_progress_fn2 */

/* Metadata-only discovery: BFS sitemaps + outlinks, storing source_registry rows
   (url + linking-page title + anchor) WITHOUT scraping pages into the corpus.
   scope: "host" (default) or "domain". Returns 0 on success. */
int discover_site(const char *seed, int max_pages, const char *scope,
                  int allow_external, crawl_progress_fn2 on_progress, void *ctx,
                  volatile int *cancel);

#endif