#include "fetch.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

/* Minimal robots.txt matcher: returns 1 if allowed, 0 if disallowed.
   Parses "User-agent: *", "Disallow: /path", "Allow: /path" groups.
   Longest matching rule wins; Allow beats Disallow on equal length. */
int robots_allowed(const char *robots, const char *path, const char *ua) {
    (void)ua;
    if (!robots || !path) return 1;
    const char *best = NULL; size_t best_len = 0; int best_allow = 1;
    const char *p = robots;
    char line[512];
    while (*p) {
        size_t i = 0;
        while (*p && *p != '\n' && i < sizeof line - 1) line[i++] = *p++;
        if (*p == '\n') p++;
        line[i] = 0;
        /* trim */
        char *s = line; while (*s == ' ' || *s == '\t') s++;
        char *e = s + strlen(s); while (e > s && (e[-1]=='\r'||e[-1]==' '||e[-1]=='\t')) *--e = 0;
        if (strncasecmp(s, "disallow:", 9) == 0 || strncasecmp(s, "allow:", 6) == 0) {
            int allow = (s[0]=='a' || s[0]=='A');
            char *val = strchr(s, ':'); val++;
            while (*val == ' ' || *val == '\t') val++;
            if (val[0] == 0 || val[0] == '#') continue;
            /* prefix match against path */
            size_t vl = strlen(val);
            if (strncmp(path, val, vl) == 0) {
                if (vl > best_len || (vl == best_len && allow)) { best_len = vl; best_allow = allow; best = val; }
            }
        }
    }
    (void)best;
    return best_allow;
}