#include "ollama.h"
#include "update.h"
#include <stdio.h>
#include <string.h>

int ollama_available(void) {
    char out[256];
    char *av[] = { "ollama", "list", NULL };
    int rc = msearch_run(av, out, sizeof out);
    return rc == 0;
}

int ollama_pull(const char *name, char *out, size_t outsz) {
    if (!name || !name[0]) { snprintf(out, outsz, "no model name"); return 1; }
    char *av[] = { "ollama", "pull", (char *)name, NULL };
    int rc = msearch_run(av, out, outsz);
    return rc;
}