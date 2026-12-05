#ifndef MSEARCH_EXTRACT_H
#define MSEARCH_EXTRACT_H
#include <stddef.h>

typedef struct {
    char *title;          /* first <title> (entity-decoded, normalized), or NULL */
    char **passages;      /* normalized passage texts */
    size_t passage_count;
} extract_result_t;

/* Extract title + passages from a body given its normalized media type.
   Returns 0 on success (possibly zero passages), -1 on allocation failure. */
int extract_content(const char *media_type,
                    const unsigned char *body, size_t len,
                    extract_result_t *out);

/* Capability-based extraction with status.
   parse_status: 0=ok, 1=unsupported, 2=binary, 3=error.
   parse_note:   nullable human note (e.g. "raw truncated"). */
int extract_content_ex(const char *media_type,
                       const unsigned char *body, size_t len,
                       extract_result_t *out,
                       int *parse_status, const char **parse_note);

void extract_result_free(extract_result_t *r);

/* Extract up to max href values from HTML. Returns count. */
int extract_links(const char *html, char out[][1024], int max);

/* Classify a normalized media type.
   Returns: 0=html, 1=json, 2=other, 3=xml, 4=csv/tsv, 5=text, 6=pdf, 7=binary. */
int extract_classify(const char *media_type);

#endif