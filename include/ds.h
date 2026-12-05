#ifndef MSEARCH_DS_H
#define MSEARCH_DS_H

/* Keyless data-science connectors. Each stores metadata as a searchable page
   and records provenance via source_registry.via. Return 0 on success. */
int ds_arxiv(const char *query, int max, const char *mem_path);
int ds_datagov(const char *query, int max, const char *mem_path);
int ds_oai(const char *base, const char *set, const char *prefix, const char *mem_path);
int ds_github(const char *repo, const char *path, const char *mem_path);

#endif