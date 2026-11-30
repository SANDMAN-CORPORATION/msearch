#include "ollama.h"
#include "update.h"
#include <stdio.h>
#include <string.h>

int ollama_available(void) {
    char out[256];
    /* `command -v ollama` (POSIX) / `where ollama` (Windows) is more reliable
       than `ollama list`, which can return non-zero when no models are pulled. */
#ifdef _WIN32
    char *av[] = { "where", "ollama", NULL };
#else
    char *av[] = { "sh", "-c", "command -v ollama", NULL };
#endif
    int rc = msearch_run(av, out, sizeof out);
    return rc == 0 && out[0] && strstr(out, "not found") == NULL;
}

int ollama_pull(const char *name, char *out, size_t outsz) {
    if (!name || !name[0]) { snprintf(out, outsz, "no model name"); return 1; }
    char *av[] = { "ollama", "pull", (char *)name, NULL };
    int rc = msearch_run(av, out, outsz);
    return rc;
}