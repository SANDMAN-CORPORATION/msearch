#ifndef MSEARCH_AGENT_CAP_H
#define MSEARCH_AGENT_CAP_H
#include <stddef.h>
#include "agent.h"

typedef enum {
    MS_CAP_SEARCH, MS_CAP_INVESTIGATE, MS_CAP_RESEARCH, MS_CAP_FETCH,
    MS_CAP_CRAWL, MS_CAP_JOB_STATUS, MS_CAP_JOB_CANCEL, MS_CAP_JOB_RESUME,
    MS_CAP_JOB_RESULT, MS_CAP_RETRIEVAL, MS_CAP_EVIDENCE,
    MS_CAP_EXPLANATION, MS_CAP_EXPORT
} ms_cap_op_t;

typedef struct {
    char request_id[64];
    ms_cap_op_t op;
    ms_mode_t mode;                 /* used by search/investigate/research */
    ms_slice_t input;               /* query / url / evidence query */
    size_t max_queries;
    size_t max_results;
    size_t max_seconds;
    size_t max_bytes;
    const char *const *include_hosts; size_t include_hosts_count;
    const char *const *exclude_hosts; size_t exclude_hosts_count;
    const char *file;               /* export target (server-local) */
    const char *format;             /* export format: csv|md|bib|graph */
    volatile int *cancel;
} agent_cap_request_t;

typedef struct { char id[80]; const char *type; const char *payload_json; } agent_cap_event_t;
typedef int (*agent_cap_event_fn)(void *ctx, const agent_cap_event_t *event);

/* Protocol-independent capability dispatch. Returns 0 ok, -1 error (emits `error`). */
int agent_cap_invoke(agent_t *a, const agent_cap_request_t *req,
                     agent_cap_event_fn emit, void *ctx);

const char *agent_cap_op_name(ms_cap_op_t op);

#endif