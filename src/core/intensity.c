#include "intensity.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>

int intensity_parse(const char *s) {
    if (!s || !*s) return 2;
    if (strcasecmp(s, "low") == 0) return 0;
    if (strcasecmp(s, "medium") == 0) return 2;
    if (strcasecmp(s, "high") == 0) return 4;
    int n = atoi(s);
    if (n < 1) n = 1;
    if (n > 5) n = 5;
    /* map 1->0, 2->2, 3->2, 4->4, 5->4 */
    if (n == 1) return 0;
    if (n >= 4) return 4;
    return 2;
}

intensity_preset_t intensity_preset(int level) {
    intensity_preset_t p;
    switch (level) {
        case 0:  /* low */
            p.max_queries = 1; p.max_results = 5;  p.sources = 3;
            p.depth = 1; p.max_pages = 50;   p.threshold = 0.55;
            break;
        case 4:  /* high */
            p.max_queries = 6; p.max_results = 20; p.sources = 20;
            p.depth = 5; p.max_pages = 1000; p.threshold = 0.20;
            break;
        default: /* medium */
            p.max_queries = 4; p.max_results = 10; p.sources = 8;
            p.depth = 3; p.max_pages = 200;  p.threshold = 0.35;
            break;
    }
    return p;
}