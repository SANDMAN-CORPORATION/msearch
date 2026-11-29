#ifndef MSEARCH_TUI_H
#define MSEARCH_TUI_H
#include "db.h"
#include "search_provider.h"

/* Full-screen TUI. Returns 0 on clean exit, -1 if unsupported (caller falls back). */
int tui_run(ms_db_t *db, search_provider_t *provider, volatile int *cancel);

#endif