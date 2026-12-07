#ifndef MSEARCH_JSON_H
#define MSEARCH_JSON_H

#include "jsmn.h"
#include <stddef.h>

/* Number of tokens spanned by the value at index idx (including itself). */
int json_span(const jsmntok_t *t, int n, int idx);

/* Top-level key lookup returning the value as a NUL-terminated (raw, undecoded)
   string into out/cap. Returns 1 on found string/primitive. */
int jget(const char *js, size_t len, const char *key, char *out, size_t cap);

/* Decode a JSON string token's raw bytes (between quotes) into dst.
   Handles \", \\, \/, \b\f\n\r\t, \uXXXX (encoded as UTF-8). Returns 1 on
   success, 0 on malformed/truncated/overflow. */
int json_decode_string(const char *src, size_t len, char *dst, size_t dstcap);

#endif
