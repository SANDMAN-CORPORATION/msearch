#ifndef MSEARCH_GUIDE_H
#define MSEARCH_GUIDE_H
#include <stddef.h>

typedef struct {
    char provider[64];
    char searxng_url[256];
    char brave_api_key[128];
} ms_config_t;

/* Load ~/.msearch/config (KEY=VALUE). Returns 1 if the file existed, 0 otherwise. */
int config_load(ms_config_t *out);

/* Look up a single key from the config file. Returns 1 if found. */
int config_get(const char *key, char *out, size_t cap);

/* Interactive first-run chooser. Writes ~/.msearch/config (0600) or prints steps.
   assume_yes: never prompt, just print guidance. Returns 0 on success. */
int guide_run(const char *mem_path, int assume_yes);

#endif