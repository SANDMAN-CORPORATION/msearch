#ifndef MSEARCH_SEARCH_PROVIDER_H
#define MSEARCH_SEARCH_PROVIDER_H
#include <stddef.h>
#include "db.h"

/* Domain matching helpers (M2). Used by search_provider_native.
   Exposed for testing. */
int search_host_matches(const char *pattern, const char *host);
int search_host_allowed(const char *host,
                        const char * const *include_hosts,
                        size_t include_count,
                        const char * const *exclude_hosts,
                        size_t exclude_count);

typedef struct {
    const char *text;
    const char *perspective;
    size_t max_results;

    long   timeout_ms;
    size_t max_response_bytes;

    const volatile int *cancel;

    /* M2 domain filter. Arrays are borrowed; caller retains ownership.
       Hosts are compared case-insensitively with dot-boundary suffix match.
       Empty include list = no include restriction.
       Non-empty exclude list = matching hosts are always dropped.
       Exclude takes precedence over include. */
    const char * const *include_hosts;
    size_t include_hosts_count;
    const char * const *exclude_hosts;
    size_t exclude_hosts_count;
} search_request_t;

typedef struct {
    const char *url;
    const char *title;
    const char *snippet;
    int provider_rank;
    long long published_at;
} search_result_t;

typedef int (*search_sink_fn)(void *ctx, const search_result_t *result);

typedef struct search_provider search_provider_t;

typedef int  (*search_execute_fn)(search_provider_t *,
                                  const search_request_t *,
                                  search_sink_fn, void *);
typedef void (*search_close_fn)(search_provider_t *);

struct search_provider {
    const char *name;
    search_execute_fn execute;
    search_close_fn   close;
    void *ctx;

    const char *err_component;
    const char *err_code;
    const char *err_message;
    int         err_retryable;

    size_t last_response_bytes;
};

search_provider_t *search_provider_stub(void);
search_provider_t *search_provider_brave(void);
search_provider_t *search_provider_searxng(void);
search_provider_t *search_provider_native(ms_db_t *db);
search_provider_t *search_provider_ddg(void);
search_provider_t *search_provider_web(void);

/* name == NULL reads MSEARCH_PROVIDER; default "native".
   Recognized: "native", "local" (alias for native), "stub", "brave", "searxng".
   Returns NULL on unknown name. db is borrowed; caller retains ownership. */
search_provider_t *search_provider_create(const char *name, ms_db_t *db);

#endif