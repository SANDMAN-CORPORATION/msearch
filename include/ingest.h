#ifndef MSEARCH_INGEST_H
#define MSEARCH_INGEST_H

/* Bulk ingest (explicit, opt-in). Return 0 on success. */
int ingest_commoncrawl(const char *pattern, int limit, const char *crawl, const char *mem_path);
int ingest_wikipedia(const char *title, const char *lang, const char *mem_path);

#endif