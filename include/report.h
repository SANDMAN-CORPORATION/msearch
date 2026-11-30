#ifndef MSEARCH_REPORT_H
#define MSEARCH_REPORT_H
#include <stddef.h>

/* Write an end-of-session Markdown report. Returns 0 on success. */
int report_write(const char *session_id, int queries, int sources,
                 const char *dataset, const char *highlights);

#endif