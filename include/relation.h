#ifndef MSEARCH_RELATION_H
#define MSEARCH_RELATION_H
#include <stddef.h>
#include <stdint.h>

/* 64-bit SimHash of a text (token shingles). */
uint64_t simhash(const char *text);

/* Hamming distance between two hashes. */
int hamming64(uint64_t a, uint64_t b);

/* Near-duplicate if hamming distance <= threshold (default 3). */
int is_near_duplicate(uint64_t a, uint64_t b, int threshold);

#endif