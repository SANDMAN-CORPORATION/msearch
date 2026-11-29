#include "query.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static const char *STOP[] = {
    "a","an","the","of","to","in","on","at","for","and","or","is","are",
    "was","were","be","been","being","by","with","from","as","that","this",
    "these","those","it","its","what","who","when","where","why","how",
    "which","do","does","did","can","could","would","should","will",
    NULL
};

static int is_stop(const char *s) {
    for (int i = 0; STOP[i]; i++) if (strcmp(s, STOP[i]) == 0) return 1;
    return 0;
}

static int want_token(const char *s, size_t l) {
    if (l == 0) return 0;
    if (is_stop(s)) return 0;
    if (l >= 3) return 1;
    if (l == 1 && isdigit((unsigned char)s[0])) return 1;
    /* length-2 non-stopword: accept (acronyms like "ai", "m0", "os") */
    return 1;
}

typedef struct { const char *p; size_t len; } tok_t;

int query_plan_build(const char *input, size_t input_len,
                     size_t max_queries, query_plan_t *out) {
    out->items = NULL; out->count = 0;
    if (!input || input_len == 0 || max_queries == 0) return -1;

    if (input_len > 2048) input_len = 2048;
    char *buf = malloc(input_len + 1);
    if (!buf) return -1;
    memcpy(buf, input, input_len); buf[input_len] = 0;
    for (size_t i = 0; i < input_len; i++)
        if (buf[i] >= 'A' && buf[i] <= 'Z') buf[i] += 32;

    /* Tokenize, filter stopwords, dedup (first occurrence wins).
       Dedup prevents lexical_fit dilution when the same term appears
       more than once across the current turn and its shallow context
       (Spec §10 concatenates prior-turn text with the current text,
       so shared words like "wasi" appear twice before dedup).
       Determinism is preserved: same input -> same first-seen order. */
    tok_t toks[48]; int ntok = 0;
    char *p = buf;
    while (*p && ntok < 48) {
        while (*p && !isalnum((unsigned char)*p)) p++;
        if (!*p) break;
        char *s = p;
        while (*p && isalnum((unsigned char)*p)) p++;
        size_t l = (size_t)(p - s);
        char save = *p; *p = 0;
        int keep = want_token(s, l);
        *p = save;
        if (keep) {
            int dup = 0;
            for (int k = 0; k < ntok; k++) {
                if (toks[k].len == l && memcmp(toks[k].p, s, l) == 0) {
                    dup = 1; break;
                }
            }
            if (!dup) { toks[ntok].p = s; toks[ntok].len = l; ntok++; }
        }
        if (save == 0) break;
        p++;
    }
    if (ntok == 0) { free(buf); return -1; }

    /* Assemble base query: tokens joined by single spaces, no aliasing. */
    char base[512]; size_t bl = 0; base[0] = 0;
    for (int i = 0; i < ntok; i++) {
        if (bl && bl + 1 < sizeof base) { base[bl++] = ' '; base[bl] = 0; }
        size_t avail = sizeof base - 1 - bl;
        size_t n = toks[i].len < avail ? toks[i].len : avail;
        memcpy(base + bl, toks[i].p, n);
        bl += n; base[bl] = 0;
    }

    /* Original (lowercased, whitespace-collapsed) text — used for the base
       perspective so external providers get a natural query (stopwords kept). */
    char orig[512]; size_t ol = 0; orig[0] = 0;
    {
        int sp = 0;
        for (size_t i = 0; buf[i] && ol + 1 < sizeof orig; i++) {
            char c = buf[i];
            if (c==' '||c=='\t'||c=='\n'||c=='\r') { sp = 1; continue; }
            if (sp && ol > 0) orig[ol++] = ' ';
            sp = 0; orig[ol++] = c;
        }
        orig[ol] = 0;
    }

    static const struct { const char *sfx; const char *name; } P[4] = {
        { "",               "base"           },
        { " definition",    "definition"     },
        { " implementation","implementation" },
        { " research",      "research"       },
    };

    size_t n = 4;
    if (max_queries < n) n = max_queries;
    out->items = calloc(n, sizeof(*out->items));
    if (!out->items) { free(buf); return -1; }
    for (size_t i = 0; i < n; i++) {
        char q[600];
        const char *stem = (i == 0 && orig[0]) ? orig : base;
        snprintf(q, sizeof q, "%s%s", stem, P[i].sfx);
        out->items[i].text = strdup(q);
        out->items[i].perspective = strdup(P[i].name);
    }
    out->count = n;
    free(buf);
    return 0;
}

void query_plan_free(query_plan_t *plan) {
    if (!plan || !plan->items) return;
    for (size_t i = 0; i < plan->count; i++) {
        free(plan->items[i].text);
        free(plan->items[i].perspective);
    }
    free(plan->items);
    plan->items = NULL; plan->count = 0;
}