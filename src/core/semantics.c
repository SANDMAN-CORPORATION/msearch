#include "semantics.h"
#include <ctype.h>
#include <string.h>
#include <stdio.h>

static const char *STOP[] = {"a","an","the","of","to","in","on","at","for","and","or",
    "is","are","was","were","be","by","with","from","as","that","this","it","what","who",
    "when","where","why","how","which","do","does","did","can","could","would","should",NULL};

static int is_stop(const char *s, size_t l) {
    for (int i = 0; STOP[i]; i++) if (strlen(STOP[i]) == l && strncmp(STOP[i], s, l) == 0) return 1;
    return 0;
}

int sem_terms(const char *text, char terms[][32], int max) {
    int n = 0;
    const char *p = text;
    while (*p && n < max) {
        while (*p && !isalnum((unsigned char)*p)) p++;
        if (!*p) break;
        const char *s = p;
        while (*p && isalnum((unsigned char)*p)) p++;
        size_t l = (size_t)(p - s);
        if (l < 3 || l >= 32 || is_stop(s, l)) continue;
        int dup = 0;
        for (int i = 0; i < n; i++) if (strlen(terms[i]) == l && strncmp(terms[i], s, l) == 0) { dup = 1; break; }
        if (!dup) { memcpy(terms[n], s, l); terms[n][l] = 0; n++; }
    }
    return n;
}

static const char *sp(sqlite3 *h) {
    sqlite3_stmt *st = NULL;
    static char buf[8]; buf[0] = 0;
    if (sqlite3_prepare_v2(h, "SELECT 1 FROM mem.link LIMIT 1", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) snprintf(buf, sizeof buf, "mem.");
        sqlite3_finalize(st);
    }
    return buf;
}

int sem_expand(sqlite3 *h, const char *query, const char *dataset, char *out, size_t outsz) {
    out[0] = 0;
    if (!h || !query) return 0;
    const char *p = sp(h);
    char qterms[16][32];
    int nq = sem_terms(query, qterms, 16);
    if (nq == 0) return 0;

    /* For each query term, find passages containing it and collect co-occurring terms. */
    char cooc[64][32]; int ncooc = 0;
    char sql[512], like[64];
    for (int i = 0; i < nq; i++) {
        snprintf(like, sizeof like, "%%%s%%", qterms[i]);
        const char *dq = (dataset && dataset[0]) ? " AND 1=1" : "";
        snprintf(sql, sizeof sql,
            "SELECT p.text FROM %spassage p JOIN %spage pg ON pg.id=p.page_id "
            "JOIN %slink l ON l.id=pg.link_id WHERE p.text LIKE ?%s LIMIT 20", p, p, p, dq);
        sqlite3_stmt *st = NULL;
        if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) != SQLITE_OK) continue;
        sqlite3_bind_text(st, 1, like, -1, SQLITE_STATIC);
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char *txt = (const char *)sqlite3_column_text(st, 0);
            char cterms[16][32];
            int nc = sem_terms(txt ? txt : "", cterms, 16);
            for (int k = 0; k < nc && ncooc < 64; k++) {
                int isq = 0, dup = 0;
                for (int z = 0; z < nq; z++) if (strcmp(cterms[k], qterms[z]) == 0) isq = 1;
                if (isq) continue;
                for (int z = 0; z < ncooc; z++) if (strcmp(cterms[k], cooc[z]) == 0) dup = 1;
                if (!dup) { snprintf(cooc[ncooc], 32, "%s", cterms[k]); ncooc++; }
            }
        }
        sqlite3_finalize(st);
    }

    size_t j = 0;
    for (int i = 0; i < ncooc && j + 1 < outsz; i++) {
        if (j) out[j++] = ' ';
        size_t l = strlen(cooc[i]);
        if (j + l + 1 >= outsz) break;
        memcpy(out + j, cooc[i], l); j += l;
    }
    out[j] = 0;
    return ncooc;
}