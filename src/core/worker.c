#define _GNU_SOURCE
#include "worker.h"
#include "crawl.h"
#include "db.h"
#include "ms_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>

#define QDIR ".devx"
#define LOG (QDIR "/crawl.log")
#define LOCK (QDIR "/crawl.lock")

static void logline(const char *fmt, ...) {
    FILE *f = fopen(LOG, "a");
    if (!f) return;
    time_t t = time(NULL);
    char ts[32]; strftime(ts, sizeof ts, "%Y-%m-%dT%H:%M:%S", localtime(&t));
    fprintf(f, "%s ", ts);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f);
    fclose(f);
}

/* Drain the persistent frontier (all pending URLs), not a JSON queue. */
int worker_run_once(void) {
    int rc = crawl_drain(NULL, NULL, NULL, NULL);
    logline("drain rc=%d", rc);
    return rc == 0;
}

int worker_loop(void) {
    int n = worker_run_once() ? 1 : 0;
    logline("worker done processed=%d", n);
    return n;
}

int worker_alive(void) {
    FILE *f = fopen(LOCK, "r");
    if (!f) return 0;
    int pid = 0; if (fscanf(f, "%d", &pid) != 1) { fclose(f); return 0; }
    fclose(f);
    if (pid <= 0) return 0;
#ifdef _WIN32
    return 1; /* no kill(0) on Windows; assume alive */
#else
    return kill(pid, 0) == 0;
#endif
}