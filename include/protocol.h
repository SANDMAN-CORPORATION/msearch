#ifndef MSEARCH_PROTOCOL_H
#define MSEARCH_PROTOCOL_H
#include <stddef.h>

typedef struct {
    const char *request_id;
    const char *mode;
    const char *text;
    size_t max_queries;
    size_t max_results_per_query;
    size_t max_seconds;
    size_t max_bytes;
    int use_memory;
    int recrawl_memory;
    int model_enabled;

    /* M2 domain filter. Owned; freed by protocol_free_request. */
    char **include_hosts;
    size_t include_hosts_count;
    char **exclude_hosts;
    size_t exclude_hosts_count;
} protocol_request_t;

int  protocol_decode_request(const char *json, size_t len, protocol_request_t *out);
void protocol_free_request(protocol_request_t *req);
int  protocol_emit_event(const char *request_id, unsigned long seq,
                         const char *event, const char *payload_json);
int  protocol_mode_from_str(const char *s);

#endif