#ifndef MSEARCH_CLI_H
#define MSEARCH_CLI_H
#include "db.h"
#include "search_provider.h"

int cli_run_loop(ms_db_t *db, search_provider_t *provider, volatile int *cancel);
int cli_run_one (ms_db_t *db, search_provider_t *provider,
                 const char *text, volatile int *cancel);

#endif