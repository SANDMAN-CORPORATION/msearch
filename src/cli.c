#include "cli.h"
#include "agent.h"
#include "protocol.h"
#include "ms_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *request_id; unsigned long seq; } emit_ctx_t;

static int cli_emit(void *ctx, const agent_event_t *ev) {
    emit_ctx_t *c = ctx;
    protocol_emit_event(c->request_id, ++c->seq, ev->type, ev->payload_json);
    return 0;
}

static void json_escape(const char *in, char *out, size_t outsz) {
    size_t j = 0;
    for (const char *p = in; *p && j + 6 < outsz; p++) {
        unsigned char c = (unsigned char)*p;
        if      (c == '"' || c == '\\') { out[j++]='\\'; out[j++]=(char)c; }
        else if (c == '\n') { out[j++]='\\'; out[j++]='n'; }
        else if (c == '\r') { out[j++]='\\'; out[j++]='r'; }
        else if (c == '\t') { out[j++]='\\'; out[j++]='t'; }
        else if (c < 0x20)  { j += (size_t)snprintf(out+j, outsz-j, "\\u%04x", c); }
        else out[j++] = (char)c;
    }
    out[j] = 0;
}

static int run_text(agent_t *a, const char *text, volatile int *cancel,
                    const char *rid) {
    LOGI("cli: request_id=%s text='%s'\n", rid, text);

    char esc[4096];
    json_escape(text, esc, sizeof esc);

    char reqjson[6144];
    snprintf(reqjson, sizeof reqjson,
        "{\"protocol\":\"msearch/0.1\",\"type\":\"request\","
        "\"request_id\":\"%s\",\"mode\":\"rank\","
        "\"input\":{\"text\":\"%s\"},"
        "\"search\":{\"use_memory\":true},"
        "\"budget\":{\"queries\":4,\"results_per_query\":10,"
        "\"seconds\":30,\"bytes\":4000000},"
        "\"model\":{\"enabled\":false}}",
        rid, esc);

    LOGT("cli: request JSON = %s\n", reqjson);

    protocol_request_t pr;
    memset(&pr, 0, sizeof pr);
    if (protocol_decode_request(reqjson, strlen(reqjson), &pr) != 0) {
        protocol_emit_event(rid, 1, "error",
            "{\"status\":\"internal_error\",\"errors\":[{\"component\":\"protocol\","
            "\"code\":\"malformed_request\",\"retryable\":false}]}");
        return -1;
    }

    int mode = protocol_mode_from_str(pr.mode);
    agent_request_t ar; memset(&ar, 0, sizeof ar);
    ar.request_id = pr.request_id;
    ar.mode = (mode < 0) ? MS_MODE_RANK : (ms_mode_t)mode;
    ar.input_text.ptr = pr.text;
    ar.input_text.len = strlen(pr.text);
    ar.max_queries = pr.max_queries;
    ar.max_results_per_query = pr.max_results_per_query;
    ar.max_seconds = pr.max_seconds;
    ar.max_bytes = pr.max_bytes;
    ar.use_memory = pr.use_memory;
    ar.model_enabled = pr.model_enabled;
    ar.include_hosts = (const char * const *)pr.include_hosts;
    ar.include_hosts_count = pr.include_hosts_count;
    ar.exclude_hosts = (const char * const *)pr.exclude_hosts;
    ar.exclude_hosts_count = pr.exclude_hosts_count;
  
    emit_ctx_t ec = { pr.request_id, 0 };
    int rc = agent_run(a, &ar, cli_emit, &ec);

    protocol_free_request(&pr);
    (void)cancel;
    return rc;
}

int cli_run_one(ms_db_t *db, search_provider_t *provider,
                const char *text, volatile int *cancel) {
    agent_t *a = agent_create(db, provider);
    if (!a) return -1;
    agent_set_cancel_flag(a, cancel);
    int rc = run_text(a, text, cancel, "000001");
    agent_destroy(a);
    return rc;
}

int cli_run_loop(ms_db_t *db, search_provider_t *provider, volatile int *cancel) {
    /* One agent for the whole session. This makes turn_seq monotonic
       and last_user_text survive across turns (M0 §10). */
    agent_t *a = agent_create(db, provider);
    if (!a) return -1;
    agent_set_cancel_flag(a, cancel);

    unsigned long counter = 0;
    char line[4096];
    for (;;) {
        fputs("> ", stderr); fflush(stderr);
        if (!fgets(line, sizeof line, stdin)) break;
        size_t n = strlen(line);
        while (n && (line[n-1] == '\n' || line[n-1] == '\r')) line[--n] = 0;
        if (n == 0) break;

        char rid[16];
        snprintf(rid, sizeof rid, "%06lu", ++counter);
        run_text(a, line, cancel, rid);
        if (cancel && *cancel) break;
    }
    agent_destroy(a);
    return 0;
}