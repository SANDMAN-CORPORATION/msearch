#include "ms_log.h"
#include <stdlib.h>

int ms_debug = 0;

void ms_log_init(void) {
    const char *v = getenv("MSEARCH_DEBUG");
    if (v && v[0] && v[0] != '0')
        ms_debug = (v[0] >= '2') ? 2 : 1;
}