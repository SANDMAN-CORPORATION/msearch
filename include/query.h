#ifndef MSEARCH_QUERY_H
#define MSEARCH_QUERY_H
#include <stddef.h>
#include <sqlite3.h>

typedef struct {
    char *text;
    char *perspective;
} query_plan_item_t;

typedef struct {
    query_plan_item_t *items;
    size_t count;
} query_plan_t;

int query_plan_build(const char *input, size_t input_len,
                     size_t max_queries, query_plan_t *out);
void query_plan_free(query_plan_t *plan);

/* Local deterministic queries + overview (data science). */
int cmd_stats(sqlite3 *h);
int cmd_query(sqlite3 *h, const char *q);
int cmd_graph(sqlite3 *h);

#endif