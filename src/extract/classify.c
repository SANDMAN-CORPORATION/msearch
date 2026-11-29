#include "extract.h"
#include <string.h>
#include <strings.h>

/* Returns 0=html, 1=json, 2=other. */
int extract_classify(const char *media_type) {
    if (!media_type) return 2;
    if (strstr(media_type, "html")) return 0;
    if (strstr(media_type, "json")) return 1;
    return 2;
}