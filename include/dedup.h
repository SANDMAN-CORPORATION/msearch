#ifndef MSEARCH_DEDUP_H
#define MSEARCH_DEDUP_H
#include <sqlite3.h>
#include <stddef.h>

/* MinHash signature: num_hashes 32-bit values. Caller frees *out. Returns count or 0. */
int minhash_signature(const char *text, unsigned int **out, int num_hashes);

/* Fill out_buckets[0..bands-1] with LSH bucket ids for a signature. Returns bands. */
int minhash_bands(const unsigned int *sig, int num_hashes, int bands, int rows,
                  int *out_buckets);

/* Near-duplicate gate at acquire. Returns 1 if a near-duplicate exists (skip), 0 if new. */
int dedup_check(sqlite3 *h, const char *text, const char *host, const char *coll);

/* Record a page's dedup sketches (simhash + minhash bands) after acquire. */
void dedup_record(sqlite3 *h, long long page_id, const char *text);

/* Strip passages repeated across the same host/collection (boilerplate). Returns kept. */
int dedup_strip_boilerplate(sqlite3 *h, long long page_id, const char *host, const char *coll);

/* Gzip raw_body in place (HAVE_ZLIB). Returns bytes saved (>=0) or -1. */
long long compact_raw_body(sqlite3 *h, long long page_id);

#endif