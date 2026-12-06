#ifndef MSEARCH_HTTP_H
#define MSEARCH_HTTP_H
#include <stddef.h>

/* Bounded HTTP request framing (test seam). Returns 0 ok, -1 malformed, -2 too large. */
int read_request(int fd, char *req, size_t cap,
                 char *method, size_t mcap, char *path, size_t pcap,
                 char *query, size_t qcap, char **body, size_t *body_len);

/* Top-level JSON field extraction (test seam). Returns 1 if found. */
int jget(const char *js, size_t len, const char *key, char *out, size_t cap);

#endif