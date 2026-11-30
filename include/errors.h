#ifndef MSEARCH_ERRORS_H
#define MSEARCH_ERRORS_H
#include <stddef.h>

typedef enum {
    MS_ERR_PROVIDER, MS_ERR_NETWORK, MS_ERR_TOOL, MS_ERR_MODEL,
    MS_ERR_CORPUS, MS_ERR_URL, MS_ERR_INTERNAL
} ms_err_code_t;

typedef struct {
    ms_err_code_t code;
    const char *stage;
    const char *message;
    const char *fix;
    int recoverable;
} ms_error_t;

/* Render a colored error card (message + fix + run: hint). Plain when no TTY. */
void ms_error_render(const ms_error_t *e);

#endif