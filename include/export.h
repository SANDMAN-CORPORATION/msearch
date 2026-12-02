#ifndef MSEARCH_EXPORT_H
#define MSEARCH_EXPORT_H
#include <sqlite3.h>

int export_csv(sqlite3 *h, const char *file);
int export_md(sqlite3 *h, const char *file);
int export_graph(sqlite3 *h, const char *file);  /* GraphML */
int export_bib(sqlite3 *h, const char *file);

/* Collection-filtered variants (coll==NULL/"" => whole corpus). */
int export_csv_col(sqlite3 *h, const char *file, const char *coll);
int export_md_col(sqlite3 *h, const char *file, const char *coll);
int export_bib_col(sqlite3 *h, const char *file, const char *coll);

#endif