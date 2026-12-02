#ifndef MSEARCH_TIPS_H
#define MSEARCH_TIPS_H
#include <stdio.h>

typedef struct {
    long pages;
    long hosts;
    long passages;
    long bytes;
    int  collections;
} tips_stats_t;

/* Return a contextual next-step tip for the given action, or NULL.
   action: "add" | "crawl" | "search" | "export" | "collections" | "empty". */
const char *tips_for(const char *action, const tips_stats_t *st);

/* Print a tip to out unless suppressed (non-TTY, --json, --plain, --yes).
   Returns 1 if a tip was printed, 0 otherwise. */
int tips_emit(FILE *out, const char *action, const tips_stats_t *st, int suppressed);

/* Interactive lesson body for `msearch learn [topic]`. Returns 0 on success. */
int tips_lesson(const char *topic, FILE *out);

#endif