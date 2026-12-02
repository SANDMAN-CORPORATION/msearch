#ifndef MSEARCH_CLI_H
#define MSEARCH_CLI_H
#include "db.h"
#include "search_provider.h"

/* json=1 → NDJSON; json=0 → human-formatted (default). */
int cli_run_loop_ex(ms_db_t *db, search_provider_t *provider, volatile int *cancel, int json);
int cli_run_one_ex (ms_db_t *db, search_provider_t *provider,
                    const char *text, volatile int *cancel, int json);

/* Output mode: plain (one record/line, no color), no_color, border. */
void cli_set_output(int plain, int no_color, int border);
int  cli_plain(void);
int  cli_border(void);
int  cli_color_enabled(void);

#endif