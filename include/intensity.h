#ifndef MSEARCH_INTENSITY_H
#define MSEARCH_INTENSITY_H

typedef struct {
    int    max_queries;
    int    max_results;
    int    sources;
    int    depth;
    int    max_pages;
    double threshold;
} intensity_preset_t;

/* Parse "low|medium|high" or "1".."5" -> 0..4 (default 2 = medium). */
int intensity_parse(const char *s);

/* Exact preset for a level 0..4. */
intensity_preset_t intensity_preset(int level);

#endif