#ifndef MSEARCH_MS_LOG_H
#define MSEARCH_MS_LOG_H
#include <stdio.h>

/* 0 = silent (default), 1 = info, 2 = trace */
extern int ms_debug;
void ms_log_init(void);

#define LOGI(...) do { if (ms_debug >= 1) \
    fprintf(stderr, "[msearch] " __VA_ARGS__); } while (0)
#define LOGT(...) do { if (ms_debug >= 2) \
    fprintf(stderr, "[trace] " __VA_ARGS__); } while (0)

#endif