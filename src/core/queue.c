#include "queue.h"
#include "ms_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define QFILE ".devx/crawl-queue.json"
#define QMAX 256

static char *qfile(void) { return (char *)QFILE; }

static int load(char items[][1024]) {
    FILE *f = fopen(qfile(), "r");
    if (!f) return 0;
    char buf[16384]; size_t n = fread(buf, 1, sizeof buf - 1, f); fclose(f);
    buf[n] = 0;
    int c = 0;
    char *p = buf;
    while (c < QMAX && (p = strchr(p, '"')) != NULL) {
        p++;
        char *e = strchr(p, '"');
        if (!e) break;
        size_t l = (size_t)(e - p);
        if (l < 1024) { memcpy(items[c], p, l); items[c][l] = 0; c++; }
        p = e + 1;
    }
    return c;
}

static void save(char items[][1024], int n) {
    FILE *f = fopen(qfile(), "w");
    if (!f) return;
    fputs("[", f);
    for (int i = 0; i < n; i++) fprintf(f, "%s\"%s\"", i ? "," : "", items[i]);
    fputs("]", f);
    fclose(f);
}

int queue_add(const char *url) {
    char items[QMAX][1024];
    int n = load(items);
    if (n >= QMAX) return -1;
    snprintf(items[n], 1024, "%s", url);
    save(items, n + 1);
    return 0;
}

int queue_count(void) { char items[QMAX][1024]; return load(items); }

int queue_pop(char *out, size_t outsz) {
    char items[QMAX][1024];
    int n = load(items);
    if (n == 0) return 0;
    snprintf(out, outsz, "%s", items[0]);
    for (int i = 1; i < n; i++) snprintf(items[i-1], 1024, "%s", items[i]);
    save(items, n - 1);
    return 1;
}

void queue_clear(void) { FILE *f = fopen(qfile(), "w"); if (f) { fputs("[]", f); fclose(f); } }