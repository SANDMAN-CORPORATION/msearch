#ifndef MSEARCH_CLI_H
#define MSEARCH_CLI_H
#include "db.h"
#include "search_provider.h"

int cli_run_loop(ms_db_t *db, search_provider_t *provider, volatile int *cancel);
int cli_run_one (ms_db_t *db, search_provider_t *provider,
                 const char *text, volatile int *cancel);

/* json=1 → NDJSON; json=0 → human-formatted (default). */
int cli_run_loop_ex(ms_db_t *db, search_provider_t *provider, volatile int *cancel, int json);
int cli_run_one_ex (ms_db_t *db, search_provider_t *provider,
                    const char *text, volatile int *cancel, int json);

#endif