#include "extract.h"
#include <string.h>
#include <strings.h>

/* Returns: 0=html, 1=json, 2=other, 3=xml, 4=csv/tsv, 5=text, 6=pdf, 7=binary. */
int extract_classify(const char *media_type) {
    if (!media_type) return 2;
    if (strstr(media_type, "html")) return 0;
    if (strstr(media_type, "json")) return 1;
    if (strstr(media_type, "pdf")) return 6;
    if (strstr(media_type, "csv") || strstr(media_type, "tab-separated")) return 4;
    if (strstr(media_type, "xml")) return 3;
    if (strstr(media_type, "text/plain") || strstr(media_type, "text/")) return 5;
    /* application/octet-stream and image/* are treated as binary. */
    return 7;
}