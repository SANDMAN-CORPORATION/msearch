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

/* Resolve a possibly-relative URL reference against a base URL (RFC 3986 §5.2).
   Handles absolute refs, network-path (`//host/x`), absolute-path (`/x`), and
   relative-path merge with dot-segment removal. Returns 0 on success, -1 on
   failure or a non-http(s) result. */
int url_resolve(const char *base, const char *rel, char *out, size_t outsz);

/* Registrable domain (eTLD+1). Uses libpsl when available; otherwise a
   conservative fallback that fails closed (returns the full host) when the
   registrable domain cannot be determined confidently. */
void url_registrable_domain(const char *host, char *out, size_t outsz);

#endif