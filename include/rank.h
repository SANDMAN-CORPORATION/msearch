#ifndef MSEARCH_RANK_H
#define MSEARCH_RANK_H

typedef struct {
    double lexical_fit;
    double phrase_fit;
    double authority;
    double novelty;
    double rank_score;
} rank_breakdown_t;

int rank_result(const char *query_text, const char *title, const char *snippet,
                double authority, rank_breakdown_t *out);
int rank_result_ex(const char *query_text, const char *title, const char *snippet,
                   double authority, double novelty, rank_breakdown_t *out);
#endif