#define _GNU_SOURCE
#include "relevance.h"
#include "db.h"
#include "rank.h"
#include "fetch.h"
#include "url.h"
#include <sqlite3.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *ci_strstr(const char *hay, const char *needle) {
    if (!*needle) return (char *)hay;
    for (; *hay; hay++) {
        size_t i = 0;
        while (hay[i] && needle[i] &&
               tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (!needle[i]) return (char *)hay;
    }
    return NULL;
}

static void extract_title_local(const char *body, char *out, size_t cap) {
    out[0] = 0;
    const char *p = ci_strstr(body, "<title");
    if (!p) return;
    const char *gt = strchr(p, '>');
    if (!gt) return;
    const char *end = ci_strstr(gt + 1, "</title>");
    if (!end) return;
    size_t l = (size_t)(end - (gt + 1));
    if (l >= cap) l = cap - 1;
    memcpy(out, gt + 1, l);
    out[l] = 0;
}

static void extract_meta(const char *body, const char *name, char *out, size_t cap) {
    out[0] = 0;
    char pat[64];
    snprintf(pat, sizeof pat, "name=\"%s\"", name);
    const char *p = ci_strstr(body, pat);
    if (!p) {
        snprintf(pat, sizeof pat, "name='%s'", name);
        p = ci_strstr(body, pat);
    }
    if (!p) return;
    const char *c = ci_strstr(p, "content=");
    if (!c) return;
    c += 8;
    char q = *c;
    if (q != '"' && q != '\'') return;
    c++;
    const char *e = strchr(c, q);
    if (!e) return;
    size_t l = (size_t)(e - c);
    if (l >= cap) l = cap - 1;
    memcpy(out, c, l);
    out[l] = 0;
}

double relevance_score(const char *query, const char *title,
                       const char *snippet, const char *url) {
    char snip[2048];
    snprintf(snip, sizeof snip, "%s %s", snippet ? snippet : "", url ? url : "");
    rank_breakdown_t br;
    memset(&br, 0, sizeof br);
    if (rank_result_ex(query, title ? title : "", snip, 0.0, 1.0, &br) != 0)
        return 0.0;
    return br.rank_score;
}

int relevance_gate(ms_db_t *db, const char *query, double threshold, int limit,
                   volatile int *cancel) {
    if (!db || !query || !query[0]) return -1;
    if (limit <= 0) limit = 200;
    source_registry_t cands[256];
    if (limit > 256) limit = 256;
    int n = registry_candidates(db, query, limit, cands, 256);
    int promoted = 0;
    for (int i = 0; i < n; i++) {
        if (cancel && *cancel) break;
        char title[512];
        snprintf(title, sizeof title, "%s", cands[i].title);
        char desc[1024] = {0}, keywords[256] = {0};
        if (!title[0]) {
            fetch_result_t fr; char e[128] = {0};
            if (fetch_url_range(cands[i].url, &fr, 0, 8191, 8000, 16384, cancel, e, sizeof e) == 0) {
                char t[512];
                extract_title_local((const char *)fr.body, t, sizeof t);
                if (t[0]) snprintf(title, sizeof title, "%s", t);
                extract_meta((const char *)fr.body, "description", desc, sizeof desc);
                extract_meta((const char *)fr.body, "keywords", keywords, sizeof keywords);
                registry_upsert(db, cands[i].url, cands[i].host,
                                title[0] ? title : NULL,
                                desc[0] ? desc : NULL,
                                keywords[0] ? keywords : NULL,
                                NULL, "discovery", 0);
                fetch_result_free(&fr);
            }
        }
        char snip[1400];
        snprintf(snip, sizeof snip, "%s %s %s", desc, keywords, cands[i].snippet);
        double rel = relevance_score(query, title, snip, cands[i].url);
        if (rel >= threshold) {
            frontier_enqueue(db, cands[i].url, 0, rel);
            promoted++;
        }
    }
    return promoted;
}