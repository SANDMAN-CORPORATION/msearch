#ifndef MSEARCH_QUEUE_H
#define MSEARCH_QUEUE_H
#include <stddef.h>

int queue_add(const char *url);
int queue_count(void);
/* Pop the first URL into out; returns 1 if popped, 0 if empty. */
int queue_pop(char *out, size_t outsz);
void queue_clear(void);

#endif