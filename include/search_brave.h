#ifndef MSEARCH_SEARCH_BRAVE_H
#define MSEARCH_SEARCH_BRAVE_H
#include "search_provider.h"

search_provider_t *search_provider_brave(void);

/* Level-1 test entry point (M1 §38). Parses a Brave
   /res/v1/web/search JSON body and invokes sink for each web.results[]
   entry that has both a string title and a string url. Returns 0 on a
   well-formed body (even if empty), non-zero on parse failure.
   *count_out receives the number of results delivered. */
int brave_parse_response(const char *json, size_t len,
                         search_sink_fn sink, void *sink_ctx,
                         size_t *count_out);

#endif