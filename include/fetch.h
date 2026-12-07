#ifndef MSEARCH_FETCH_H
#define MSEARCH_FETCH_H
#include "ms_compat.h"
#include <stddef.h>

typedef struct {
    char *final_url;      /* canonicalized final URL after redirects */
    char *title;          /* first <title>, or NULL */
    long  status_code;
    char *content_type;   /* normalized media type, or NULL */
    unsigned char *body;  /* decompressed body bytes */
    size_t body_len;
    char *content_hash;   /* FNV-1a hex of raw body */
    char *etag;           /* response ETag (nullable) */
    char *last_modified;  /* response Last-Modified (nullable) */
} fetch_result_t;

/* Fetch one http(s) URL under SSRF + size + time policy.
   Returns 0 on success, -1 on rejection/failure (message in err). */
int fetch_url(const char *url, fetch_result_t *out,
              long timeout_ms, size_t max_bytes,
              volatile int *cancel, char *err, size_t errsz);

/* Conditional GET: sends If-None-Match / If-Modified-Since when etag/last_modified
   are non-empty. On a 304 the result has status_code 304 and an empty body (return 0).
   Captures the response ETag / Last-Modified into out. */
int fetch_url_cond(const char *url, const char *etag, const char *last_modified,
                   fetch_result_t *out, long timeout_ms, size_t max_bytes,
                   volatile int *cancel, char *err, size_t errsz);

typedef int (*fetch_cond_fn_t)(const char *url, const char *etag, const char *last_modified,
                               fetch_result_t *out, long timeout_ms, size_t max_bytes,
                               volatile int *cancel, char *err, size_t errsz);
void fetch_cond_set_ops(fetch_cond_fn_t fn);

/* Test seam: install a fake fetcher (NULL restores the libcurl default).
   Used by tests to exercise the crawler without network access. */
typedef int (*fetch_fn_t)(const char *url, fetch_result_t *out,
                          long timeout_ms, size_t max_bytes,
                          volatile int *cancel, char *err, size_t errsz);
void fetch_set_ops(fetch_fn_t fn);
fetch_fn_t fetch_get_ops(void);

/* Range fetch (bytes start..end) for cheap metadata reads. Falls back to the
   full body capped at max_bytes if the server ignores Range. SSRF policy is
   identical to fetch_url. Returns 0 on success. */
int fetch_url_range(const char *url, fetch_result_t *out,
                    long range_start, long range_end,
                    long timeout_ms, size_t max_bytes,
                    volatile int *cancel, char *err, size_t errsz);

typedef int (*fetch_range_fn_t)(const char *url, fetch_result_t *out,
                                long range_start, long range_end,
                                long timeout_ms, size_t max_bytes,
                                volatile int *cancel, char *err, size_t errsz);
void fetch_range_set_ops(fetch_range_fn_t fn);

void fetch_result_free(fetch_result_t *r);

/* SSRF: returns 0 if host resolves only to public addresses, -1 otherwise. */
int ssrf_host_allowed(const char *host, char *err, size_t errsz);

/* SSRF classification helpers (exposed for transport.c and tests). */
int ssrf_is_blocked_v4(unsigned int a);
int ssrf_is_blocked_v6(const struct in6_addr *a6);
int ssrf_addr_blocked(const struct sockaddr *sa);

/* Redirect policy (pure): 0 if a redirect hop is allowed (same-host, http(s),
   count remaining), -1 otherwise. Used by the fetch loop and unit tests. */
int redirect_policy_check(const char *orig_host, const char *scheme, const char *host,
                          int redirects_left, char *err, size_t errsz);

/* Pure helper: returns 0 if the scheme transition is allowed. */
int redirect_scheme_allowed(const char *orig_scheme, const char *new_scheme,
                           int allow_downgrade);

/* robots.txt: 1 if path allowed for UA, 0 if disallowed. */
int robots_allowed(const char *robots, const char *path, const char *ua);

#endif