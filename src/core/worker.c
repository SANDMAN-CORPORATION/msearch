#define _GNU_SOURCE
#include "worker.h"
#include "queue.h"
#include "crawl.h"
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

int worker_run_once(void) {
    char url[1024];
    if (!queue_pop(url, sizeof url)) return 0;
    int rc = crawl_site(url, 2, 50, "default", 0, 0, 0);
    logline("url=%s rc=%d", url, rc);
    return 1;
}

int worker_loop(void) {
    int n = 0;
    while (queue_count() > 0) { if (!worker_run_once()) break; n++; }
    logline("worker done processed=%d remaining=%d", n, queue_count());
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