#ifndef MSEARCH_AGENT_H
#define MSEARCH_AGENT_H
#include <stddef.h>
#include "db.h"
#include "search_provider.h"

typedef struct agent agent_t;

typedef struct { const char *ptr; size_t len; } ms_slice_t;

typedef enum { MS_MODE_RANK, MS_MODE_INVESTIGATE, MS_MODE_RESEARCH } ms_mode_t;

typedef struct {
    const char *request_id;
    ms_mode_t mode;
    ms_slice_t input_text;
    size_t max_queries;
    size_t max_results_per_query;
    size_t max_seconds;
    size_t max_bytes;
    size_t source_count;     /* multi-source: max distinct hosts (0 = unlimited) */
    int    intensity;        /* 0..4 preset level (informational) */
    int use_memory;
    int recrawl_memory;
    int model_enabled;

    const char * const *include_hosts;
    size_t include_hosts_count;
    const char * const *exclude_hosts;
    size_t exclude_hosts_count;
} agent_request_t;

typedef struct { const char *type; const char *payload_json; } agent_event_t;
typedef int (*agent_event_fn)(void *ctx, const agent_event_t *event);

/* Status vocabulary (additive; the legacy `status` field is preserved). */
#define MS_SEARCH_COMPLETED   "search_completed"
#define MS_SEARCH_FAILED      "search_failed"
#define MS_EVIDENCE_NONE      "not_collected"
#define MS_EVIDENCE_COLLECTED "evidence_collected"
#define MS_EVIDENCE_SUFFICIENT "evidence_sufficient"
#define MS_EVIDENCE_INSUFFICIENT "insufficient_evidence"
#define MS_EVIDENCE_CONTRADICTORY "evidence_contradictory"
#define MS_ANSWER_UNAVAILABLE "answer_unavailable"
#define MS_ANSWER_GENERATED   "answer_generated"

/* Provider is borrowed: the caller owns its lifetime. */
agent_t *agent_create(ms_db_t *db, search_provider_t *provider);
void     agent_destroy(agent_t *agent);
void     agent_set_cancel_flag(agent_t *agent, volatile int *flag);
void     agent_cancel(agent_t *agent);
int      agent_run(agent_t *a, const agent_request_t *req,
                   agent_event_fn emit, void *emit_ctx);

/* Accessors for the capability layer (agent_cap.c). Borrowed. */
ms_db_t *agent_db(agent_t *a);
search_provider_t *agent_provider(agent_t *a);

#endif