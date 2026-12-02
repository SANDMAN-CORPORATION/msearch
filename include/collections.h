#ifndef MSEARCH_COLLECTIONS_H
#define MSEARCH_COLLECTIONS_H
#include <sqlite3.h>
#include <stddef.h>
#include <stdio.h>

/* Named collections are many-to-many labels over pages. A page may belong to
   several collections. The "active" collection is stored in meta.active_collection
   and resolved by collection_current() (meta -> MSEARCH_COLLECTION -> "default"). */

/* Resolve the active collection name into out. Returns 0 on success. */
int collection_current(sqlite3 *h, char *out, size_t cap);

/* Create a collection. Returns its id (>0), 0 if it already exists, -1 on error. */
int collection_create(sqlite3 *h, const char *name);

/* Set the active collection. Returns 0 on success, -1 if it does not exist. */
int collection_use(sqlite3 *h, const char *name);

/* Label / unlabel a page into a collection. Returns 1 changed, 0 no-op, -1 error. */
int collection_label(sqlite3 *h, long long page_id, const char *name);
int collection_unlabel(sqlite3 *h, long long page_id, const char *name);

/* Rename / delete a collection (delete removes its labels only). */
int collection_rename(sqlite3 *h, const char *old_name, const char *new_name);
int collection_delete(sqlite3 *h, const char *name);

/* Human-readable listing and per-collection stats (data-science overview). */
int collections_list(sqlite3 *h, FILE *out);
int collection_stats(sqlite3 *h, const char *name, FILE *out);

#endif