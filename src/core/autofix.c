#include "autofix.h"
#include "update.h"
#include "ms_compat.h"
#include <stdio.h>
#include <string.h>

static int confirm(const char *q, int assume_yes) {
    if (assume_yes) return 1;
    if (!isatty(0)) return 0;
    fprintf(stderr, "%s [y/N] ", q);
    char buf[16]; if (!fgets(buf, sizeof buf, stdin)) return 0;
    return buf[0]=='y' || buf[0]=='Y';
}

int ms_autofix(const ms_error_t *e, int assume_yes) {
    if (!e) return 0;
    char out[1024];
    switch (e->code) {
    case MS_ERR_TOOL:
        if (confirm("Build msearch now?", assume_yes)) {
            char *av[] = {"make", "-C", "msearch", NULL};
            msearch_run(av, out, sizeof out);
            fprintf(stderr, "%s\n", out);
            return 1;
        }
        return 0;
    case MS_ERR_MODEL:
        if (confirm("Install Ollama now? (pkg install ollama)", assume_yes)) {
            char *av[] = {"pkg", "install", "-y", "ollama", NULL};
            msearch_run(av, out, sizeof out);
            fprintf(stderr, "%s\n", out);
            return 1;
        }
        return 0;
    case MS_ERR_NETWORK:
        fprintf(stderr, "  retrying may help; check connectivity.\n");
        return 0;
    case MS_ERR_CORPUS:
    case MS_ERR_INTERNAL:
        fprintf(stderr, "  run: msearch doctor\n");
        return 0;
    case MS_ERR_PROVIDER:
        fprintf(stderr, "  set MSEARCH_PROVIDER=stub for offline, or check the API key.\n");
        return 0;
    case MS_ERR_URL:
    default:
        return 0;
    }
}