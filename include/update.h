#ifndef MSEARCH_UPDATE_H
#define MSEARCH_UPDATE_H
#include <stddef.h>

/* Run argv, capture combined output. Returns exit code, or -1 on spawn fail. */
int msearch_run(char *const argv[], char *out, size_t outsz);

/* Pull latest + rebuild in src. Returns 0 on success; writes output to out. */
int msearch_update(const char *src, char *out, size_t outsz);

#endif