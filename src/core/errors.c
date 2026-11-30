#include "errors.h"
#include "ms_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int ms_use_color(void) {
    const char *t = getenv("TERM");
    return isatty(1) && t && strcmp(t, "dumb") != 0;
}

void ms_error_render(const ms_error_t *e) {
    if (!e) return;
    int c = ms_use_color();
    const char *R = c ? "\033[0m" : "", *RED = c ? "\033[31m" : "",
               *Y = c ? "\033[33m" : "", *D = c ? "\033[2m" : "", *B = c ? "\033[1m" : "";
    fprintf(stderr, "\n%s✗ %s%s%s\n", RED, B, e->message ? e->message : "error", R);
    if (e->code >= 0 && e->stage) fprintf(stderr, "%s  stage: %s%s\n", D, e->stage, R);
    if (e->fix) fprintf(stderr, "%s  fix: %s%s\n", Y, e->fix, R);
    fprintf(stderr, "%s  run: %s%s\n\n", D, e->fix ? e->fix : "msearch doctor", R);
}