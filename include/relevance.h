#ifndef MSEARCH_RELEVANCE_H
#define MSEARCH_RELEVANCE_H
#include "db.h"

/* 0..1 query relevance from title + snippet + url (lexical/phrase rank). */
double relevance_score(const char *query, const char *title,
                       const char *snippet, const char *url);

/* Promote registry candidates above `threshold` to the frontier (lazy Range
   fetch for missing title/meta). Returns #promoted, 0 if none/empty, -1 error. */
int relevance_gate(ms_db_t *db, const char *query, double threshold, int limit,
                    volatile int *cancel);

#endif