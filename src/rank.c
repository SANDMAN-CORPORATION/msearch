#include "rank.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static void lower_inplace(char *s) {
    for (; *s; s++) if (*s >= 'A' && *s <= 'Z') *s += 32;
}

static int word_in(const char *hay, const char *w) {
    size_t wl = strlen(w);
    if (!wl) return 0;
    const char *p = hay;
    while ((p = strstr(p, w)) != NULL) {
        int lok = (p == hay) || !isalnum((unsigned char)p[-1]);
        int rok = !isalnum((unsigned char)p[wl]);
        if (lok && rok) return 1;
        p++;
    }
    return 0;
}

static double clamp01(double v) {
    if (v < 0.0) return 0.0;
    if (v > 1.0) return 1.0;
    return v;
}

static char *dup_n(const char *s, size_t n) {
    char *r = malloc(n + 1);
    if (!r) return NULL;
    memcpy(r, s, n);
    r[n] = 0;
    return r;
}

/* M1 §26 frozen decision: all query terms carry equal weight (weight_i = 1). lexical_fit = matched / total.  A non-uniform weight function is deliberately NOT introduced in M1 because the specification requires "a completely specified deterministic weight function" and any heuristic chosen before real ranking evaluation would silently change the meaning of M0 scores.  Revisit only with a specific, tested weighting model. */

int rank_result_ex(const char *qt, const char *title, const char *snippet,
                   double authority, double novelty, rank_breakdown_t *out) {
    if (!out) return -1;
    if (!qt) qt = "";
    if (!title) title = "";
    if (!snippet) snippet = "";

    size_t tl = strlen(title), sl = strlen(snippet);
    char *hay = malloc(tl + sl + 2);
    if (!hay) return -1;
    memcpy(hay, title, tl); hay[tl] = ' ';
    memcpy(hay + tl + 1, snippet, sl); hay[tl + 1 + sl] = 0;
    lower_inplace(hay);

    char qbuf[512];
    strncpy(qbuf, qt, sizeof qbuf - 1); qbuf[sizeof qbuf - 1] = 0;
    lower_inplace(qbuf);

    /* Copy each token out of qbuf so the pointers stay valid past the
       loop (the in-place nulling trick aliases adjacent tokens). */
    char *terms[32]; int nt = 0;
    char *p = qbuf;
    while (*p && nt < 32) {
        while (*p && !isalnum((unsigned char)*p)) p++;
        if (!*p) break;
        char *s = p;
        while (*p && isalnum((unsigned char)*p)) p++;
        size_t l = (size_t)(p - s);
        if (l >= 2) {
            char *cpy = dup_n(s, l);
            if (cpy) terms[nt++] = cpy;
        }
    }

    int matched = 0;
    for (int i = 0; i < nt; i++) if (word_in(hay, terms[i])) matched++;
    double lex = (nt > 0) ? ((double)matched / (double)nt) : 0.0;

    double phrase = 0.0;
    for (int i = 0; i + 1 < nt; i++) {
        char big[128];
        snprintf(big, sizeof big, "%s %s", terms[i], terms[i + 1]);
        if (strstr(hay, big)) { phrase = 1.0; break; }
    }

    authority = clamp01(authority);
    novelty   = clamp01(novelty);

    double score = 0.60 * lex + 0.20 * phrase + 0.10 * authority + 0.10 * novelty;
    score = clamp01(score);

    out->lexical_fit = lex;
    out->phrase_fit  = phrase;
    out->authority   = authority;
    out->novelty     = novelty;
    out->rank_score  = score;

    for (int i = 0; i < nt; i++) free(terms[i]);
    free(hay);
    return 0;
}

int rank_result(const char *qt, const char *title, const char *snippet,
                double authority, rank_breakdown_t *out) {
    return rank_result_ex(qt, title, snippet, authority, 1.0, out);
}