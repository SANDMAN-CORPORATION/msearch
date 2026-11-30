#ifndef MSEARCH_OLLAMA_H
#define MSEARCH_OLLAMA_H
#include <stddef.h>

/* Returns 1 if `ollama` is on PATH and responds. */
int ollama_available(void);

/* Pull a model by name. Returns 0 on success; output in out. */
int ollama_pull(const char *name, char *out, size_t outsz);

#endif