#ifndef MSEARCH_SEMANTICS_H
#define MSEARCH_SEMANTICS_H
#include <stddef.h>
#include <sqlite3.h>

/* Extract up to max lowercase alnum terms (stopwords removed) from text. */
int sem_terms(const char *text, char terms[][32], int max);

/* Expand a query with top co-occurring terms from the corpus (dataset partition).
   Writes space-separated expansion into out. Returns count added. */
int sem_expand(sqlite3 *h, const char *query, const char *dataset, char *out, size_t outsz);

#endif