#include "search_provider.h"
#include "ms_log.h"
#include <stdlib.h>
#include <string.h>

static const search_result_t FIX[] = {
    { "https://example.test/wasi",
      "WASI overview",
      "Introduction to the WASI system interface and its components", 1, 0 },
    { "https://example.test/components",
      "Component Model",
      "WebAssembly component model design and implementation", 2, 0 },
    { "https://research.test/wasi-components",
      "WASI components research",
      "Research on WASI and the WebAssembly component model", 1, 0 },
    { "https://docs.test/wasi",
      "WASI documentation",
      "Reference documentation for WASI and the component model", 1, 0 },
    { "https://example.test/wasi-model",
      "WASI component model",
      "The WASI component model definition and implementation", 3, 0 },
    { "https://blog.test/wasi-2024",
      "WASI in 2024",
      "News about the WASI component model", 1, 0 },
};

static int stub_execute(search_provider_t *p, const search_request_t *req,
                        search_sink_fn sink, void *ctx) {
    p->err_component = NULL;
    p->err_code = NULL;
    p->err_message = NULL;
    p->err_retryable = 0;
    p->last_response_bytes = 0;

    size_t n = sizeof(FIX) / sizeof(FIX[0]);
    if (req->max_results > 0 && req->max_results < n) n = req->max_results;
    for (size_t i = 0; i < n; i++) {
        if (req->cancel && *req->cancel) return -1;
        if (sink(ctx, &FIX[i]) != 0) return -1;
    }
    return 0;
}

static void stub_close(search_provider_t *p) { free(p); }

search_provider_t *search_provider_stub(void) {
    search_provider_t *p = calloc(1, sizeof *p);
    if (!p) return NULL;
    p->name = "stub";
    p->execute = stub_execute;
    p->close = stub_close;
    return p;
}

/* Composite web provider: try DDG (keyless), fall back to SearXNG. */
typedef struct { search_provider_t *primary; search_provider_t *fallback; } web_ctx_t;

static int web_execute(search_provider_t *p, const search_request_t *req, search_sink_fn sink, void *ctx) {
    web_ctx_t *w = p->ctx;
    p->err_component = NULL; p->err_code = NULL; p->err_message = NULL; p->err_retryable = 0;
    int rc = w->primary->execute(w->primary, req, sink, ctx);
    p->last_response_bytes = w->primary->last_response_bytes;
    if (rc == 0) return 0;
    if (w->fallback) {
        int rc2 = w->fallback->execute(w->fallback, req, sink, ctx);
        p->last_response_bytes += w->fallback->last_response_bytes;
        if (rc2 == 0) return 0;
        p->err_component = w->fallback->err_component;
        p->err_code = w->fallback->err_code;
        p->err_message = w->fallback->err_message;
        p->err_retryable = w->fallback->err_retryable;
        return rc2;
    }
    p->err_component = w->primary->err_component;
    p->err_code = w->primary->err_code;
    p->err_message = w->primary->err_message;
    p->err_retryable = w->primary->err_retryable;
    return rc;
}

static void web_close(search_provider_t *p) {
    web_ctx_t *w = p->ctx;
    if (w) { w->primary->close(w->primary); if (w->fallback) w->fallback->close(w->fallback); }
    free(w); free(p);
}

search_provider_t *search_provider_web(void) {
    search_provider_t *primary = search_provider_ddg();
    search_provider_t *fallback = search_provider_searxng();
    web_ctx_t *w = calloc(1, sizeof *w);
    if (!w) { if (primary) primary->close(primary); if (fallback) fallback->close(fallback); return NULL; }
    w->primary = primary; w->fallback = fallback;
    search_provider_t *p = calloc(1, sizeof *p);
    if (!p) { web_close(&(search_provider_t){.ctx=w}); return NULL; }
    p->name = "web";
    p->execute = web_execute;
    p->close = web_close;
    p->ctx = w;
    return p;
}

search_provider_t *search_provider_create(const char *name, ms_db_t *db) {
    if (!name) name = getenv("MSEARCH_PROVIDER");
    if (!name || !name[0]) name = "web";                  /* web-first default (DDG→SearXNG) */
    if (strcmp(name, "web")     == 0) return search_provider_web();
    if (strcmp(name, "ddg")     == 0) return search_provider_ddg();
    if (strcmp(name, "native")  == 0) return search_provider_native(db);
    if (strcmp(name, "local")   == 0) return search_provider_native(db); /* M2 §20 alias */
    if (strcmp(name, "stub")    == 0) return search_provider_stub();
    if (strcmp(name, "brave")   == 0) return search_provider_brave();
    if (strcmp(name, "searxng") == 0) return search_provider_searxng();
    if (strcmp(name, "ddg")     == 0) return search_provider_ddg();
    return NULL;
}