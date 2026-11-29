#ifndef MSEARCH_URL_H
#define MSEARCH_URL_H
#include <stddef.h>

/* Conservative canonicalization (M1 §19–§20).
   - scheme and host lowercased
   - fragment removed
   - default port removed
   - dot segments resolved
   - known tracking parameters removed from the query
   - unknown query parameters preserved in original order
   Returns 0 on success, -1 on parse failure or non-http(s) scheme. */
int url_canonicalize(const char *in, char *out, size_t outsz);

#endif