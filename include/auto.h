#ifndef MSEARCH_AUTO_H
#define MSEARCH_AUTO_H
#include "crawl.h"

/* Load seed URLs into out (up to max, one per line). Resolution order:
   seedfile arg -> MSEARCH_SEEDS env -> ~/.msearch/seeds.txt -> built-in starter.
   Returns count (>=0) or -1. */
int auto_load_seeds(const char *seedfile, char out[][1024], int max);

/* Enqueue seeds into the frontier, run a bounded inline drain (inline_pages),
   then spawn a detached background worker to continue. inline_pages<=0 skips the
   inline phase. Returns inline pages processed (>=0) or -1 on setup error. */
int auto_seed(const char *mem_path, const char *seedfile, int inline_pages, int depth);

/* Spawn a detached worker to drain the frontier (POSIX only). Returns 0 if
   spawned or already alive, -1 if unsupported/failed. */
int auto_spawn_worker(const char *mem_path);

/* Crawl a single URL/host with bounded defaults, then spawn a worker. */
int auto_crawl_url(const char *mem_path, const char *url, int depth, int max_pages);

/* Crawl a single URL/host inline (no background worker). */
int auto_crawl_url_nw(const char *mem_path, const char *url);

#endif