#include "fetch.h"
#include <stdio.h>
#include <string.h>
#include <ctype.h>

/* robots.txt matcher — documented, tested subset (no external dependency).
 *
 * Supported:
 *   - Groups of consecutive "User-agent:" lines followed by Allow/Disallow rules.
 *   - The group whose user-agent token matches the supplied UA (case-insensitive
 *     substring) is used; if none match, the group containing "User-agent: *".
 *   - Longest matching rule wins; Allow beats Disallow on equal length.
 *   - Path wildcards: '*' matches any run of characters; a trailing '$' anchors
 *     the rule to the end of the path.
 *   - No matching group, or no matching rule  => allowed (default allow).
 *
 * Not supported (treated as non-matching / ignored): Crawl-delay, Sitemap,
 * comments after a rule on the same line, and multi-host robots.txt. These are
 * intentionally out of scope; callers must not assume full RFC 9309 compliance.
 */

typedef struct { char pat[512]; int allow; } rule_t;
typedef struct { char agents[8][128]; int nagent; rule_t rules[64]; int nrule; int star; } group_t;

static const char *ci_strstr(const char *hay, const char *needle) {
    if (!*needle) return hay;
    for (; *hay; hay++) {
        size_t i = 0;
        while (hay[i] && needle[i] &&
               tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (!needle[i]) return hay;
    }
    return NULL;
}

/* Glob match with '*' wildcards and optional '$' end anchor.
   Non-anchored patterns match a path prefix; anchored patterns match the whole path. */
static int pat_match(const char *pat, const char *path) {
    char pbuf[512];
    snprintf(pbuf, sizeof pbuf, "%s", pat);
    size_t pl = strlen(pbuf);
    int anchored = 0;
    if (pl > 0 && pbuf[pl - 1] == '$') { anchored = 1; pbuf[--pl] = 0; }

    const char *p = pbuf, *s = path, *star = NULL, *ss = NULL;
    while (*s) {
        if (*p == '*') { star = p++; ss = s; }
        else if (*p && tolower((unsigned char)*p) == tolower((unsigned char)*s)) { p++; s++; }
        else if (star) { p = star + 1; s = ++ss; }
        else break;
    }
    while (*p == '*') p++;
    if (*p != 0) return 0;
    if (anchored) return *s == 0;
    return 1;
}

int robots_allowed(const char *robots, const char *path, const char *ua) {
    if (!robots || !path) return 1;

    group_t groups[32]; int ng = 0;
    int cur = -1, last_was_agent = 0;

    const char *p = robots;
    char line[1024];
    while (*p) {
        size_t i = 0;
        while (*p && *p != '\n' && i < sizeof line - 1) line[i++] = *p++;
        if (*p == '\n') p++;
        line[i] = 0;
        char *s = line;
        while (*s == ' ' || *s == '\t') s++;
        char *e = s + strlen(s);
        while (e > s && (e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t')) *--e = 0;
        if (!s[0] || s[0] == '#') continue;

        if (strncasecmp(s, "user-agent:", 11) == 0) {
            /* A rule after user-agent lines starts a new group. */
            if (!last_was_agent && cur >= 0 && (groups[cur].nrule > 0 || groups[cur].nagent > 0))
                cur = -1;
            if (cur < 0) {
                if (ng >= 32) continue;
                cur = ng++;
                memset(&groups[cur], 0, sizeof groups[cur]);
            }
            char *v = strchr(s, ':'); v++;
            while (*v == ' ' || *v == '\t') v++;
            if (groups[cur].nagent < 8) {
                snprintf(groups[cur].agents[groups[cur].nagent], 128, "%s", v);
                if (strcmp(v, "*") == 0) groups[cur].star = 1;
                groups[cur].nagent++;
            }
            last_was_agent = 1;
            continue;
        }

        if (strncasecmp(s, "disallow:", 9) == 0 || strncasecmp(s, "allow:", 6) == 0) {
            int allow = (s[0] == 'a' || s[0] == 'A');
            char *v = strchr(s, ':'); v++;
            while (*v == ' ' || *v == '\t') v++;
            if (v[0] == 0 || v[0] == '#') { last_was_agent = 0; continue; }
            if (cur >= 0 && groups[cur].nrule < 64) {
                snprintf(groups[cur].rules[groups[cur].nrule].pat, 512, "%s", v);
                groups[cur].rules[groups[cur].nrule].allow = allow;
                groups[cur].nrule++;
            }
            last_was_agent = 0;
            continue;
        }
        /* other directives ignored */
    }

    /* Select the matching group: specific UA match first, else the '*' group. */
    int chosen = -1, star_grp = -1;
    for (int g = 0; g < ng; g++) {
        if (groups[g].star) { if (star_grp < 0) star_grp = g; }
        for (int a = 0; a < groups[g].nagent; a++) {
            const char *tok = groups[g].agents[a];
            if (strcmp(tok, "*") == 0) continue;
            if (ua && ci_strstr(ua, tok)) { chosen = g; break; }
        }
        if (chosen >= 0) break;
    }
    if (chosen < 0) chosen = star_grp;
    if (chosen < 0) return 1;   /* no applicable group: default allow */

    group_t *g = &groups[chosen];
    const char *best = NULL; size_t best_len = 0; int best_allow = 1;
    for (int r = 0; r < g->nrule; r++) {
        if (pat_match(g->rules[r].pat, path)) {
            size_t l = strlen(g->rules[r].pat);
            if (l > best_len || (l == best_len && g->rules[r].allow)) {
                best_len = l; best_allow = g->rules[r].allow; best = g->rules[r].pat;
            }
        }
    }
    (void)best;
    return best_allow;
}