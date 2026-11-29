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

void extract_result_free(extract_result_t *r);

/* Extract up to max href values from HTML. Returns count. */
int extract_links(const char *html, char out[][1024], int max);

#endif