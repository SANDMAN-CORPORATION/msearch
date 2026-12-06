#define _GNU_SOURCE
#include "extract.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

static char *ci(const char *h, const char *n) {
    if (!*n) return (char *)h;
    for (; *h; h++) { size_t i=0; while (h[i]&&n[i]&&tolower((unsigned char)h[i])==tolower((unsigned char)n[i])) i++; if(!n[i]) return (char*)h; }
    return NULL;
}

/* Extract up to max href values from HTML into out (each NUL-terminated, 1024 buf). */
int extract_links(const char *html, char out[][1024], int max) {
    int n = 0;
    const char *p = html;
    while (n < max && (p = ci(p, "href")) != NULL) {
        const char *eq = strchr(p, '=');
        if (!eq) { p += 4; continue; }
        const char *q = eq + 1;
        while (*q == ' ' || *q == '\t') q++;
        char quote = 0;
        if (*q == '"' || *q == '\'') { quote = *q; q++; }
        const char *start = q;
        while (*q && (quote ? *q != quote : !isspace((unsigned char)*q))) q++;
        size_t len = (size_t)(q - start);
        if (len > 0 && len < 1024) {
            memcpy(out[n], start, len); out[n][len] = 0;
            /* Keep absolute, network-path, absolute-path, and relative refs;
               skip fragments and non-navigational schemes. */
            const char *v = out[n];
            int skip = 0;
            if (v[0] == '#') skip = 1;
            else if (strncasecmp(v, "mailto:", 7) == 0 || strncasecmp(v, "tel:", 4) == 0 ||
                     strncasecmp(v, "javascript:", 11) == 0 || strncasecmp(v, "data:", 5) == 0 ||
                     strncasecmp(v, "about:", 6) == 0) skip = 1;
            if (!skip) n++;
        }
        p = q;
    }
    return n;
}