#ifndef MSEARCH_MODEL_H
#define MSEARCH_MODEL_H
#include <stddef.h>

/* Returns 1 if a model adapter is configured (MSEARCH_MODEL_URL set). */
int model_available(void);

/* Returns 1 if the given task may use the model. */
int model_task_policy(const char *task);

/* POST {"prompt": task} to the configured model URL; returns body in out.
   Returns 0 on success, -1 otherwise. */
int model_complete(const char *task, char *out, size_t outsz);

#endif