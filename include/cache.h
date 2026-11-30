#ifndef MSEARCH_CACHE_H
#define MSEARCH_CACHE_H
#include <stddef.h>
#include <sqlite3.h>

/* Read cached results (24h TTL) via the session (corpus attached RO). */
int cache_get(sqlite3 *h, const char *provider, const char *query, char *out, size_t outsz);

/* Write results via a short-lived RW connection to the corpus. */
int cache_put(const char *provider, const char *query, const char *results_json);

/* Clear all cached entries. */
void cache_clear(void);

#endif