#ifndef MSEARCH_EXPORT_H
#define MSEARCH_EXPORT_H
#include <sqlite3.h>

int export_csv(sqlite3 *h, const char *file);
int export_md(sqlite3 *h, const char *file);
int export_graph(sqlite3 *h, const char *file);  /* GraphML */
int export_bib(sqlite3 *h, const char *file);

#endif