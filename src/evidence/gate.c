#define _GNU_SOURCE
#include "evidence.h"
#include "url.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sqlite3.h>

int evidence_gate(int passages, int groups, int scenarios) {
    return (passages >= 3 && groups >= 2 && scenarios >= 2) ? 1 : 0;
}

/* Schema prefix: "mem." when the corpus is ATTACHed (session), else "". */
static const char *sp(sqlite3 *h) {
    static char buf[8];
    buf[0] = 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, "SELECT 1 FROM mem.link LIMIT 1", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) snprintf(buf, sizeof buf, "mem.");
        sqlite3_finalize(st);
    }
    return buf;
}

static int tokenize(const char *q, char terms[][64], int max) {
    int n = 0;
    const char *p = q;
    while (*p && n < max) {
        while (*p && !isalnum((unsigned char)*p)) p++;
        if (!*p) break;
        const char *s = p;
        while (*p && isalnum((unsigned char)*p)) p++;
        size_t l = (size_t)(p - s);
        if (l < 2 || l >= 64) continue;
        for (size_t i = 0; i < l; i++) terms[n][i] = (char)tolower((unsigned char)s[i]);
        terms[n][l] = 0;
        n++;
    }
    return n;
}

static int overlap(const char *text, char terms[][64], int nt) {
    if (!text || nt <= 0) return 0;
    int hit = 0;
    for (int i = 0; i < nt; i++) {
        /* case-insensitive substring */
        const char *h = text;
        for (; *h; h++) {
            size_t k = 0;
            while (h[k] && terms[i][k] &&
                   tolower((unsigned char)h[k]) == terms[i][k]) k++;
            if (!terms[i][k]) { hit++; break; }
        }
    }
    return hit;
}

static int has_negation(const char *text) {
    static const char *cues[] = {"not","no","never","without","contrary","reject","deny","false", NULL};
    for (int i = 0; cues[i]; i++) {
        const char *h = text;
        for (; *h; h++) {
            size_t k = 0;
            while (h[k] && cues[i][k] && tolower((unsigned char)h[k]) == cues[i][k]) k++;
            if (!cues[i][k]) return 1;
        }
    }
    return 0;
}

static int stance(const char *text, char terms[][64], int nt) {
    if (overlap(text, terms, nt) <= 0) return 0;
    return has_negation(text) ? -1 : +1;
}

static void independence_key(const char *host, const char *ownership_group,
                             char *out, size_t cap) {
    if (ownership_group && ownership_group[0]) {
        snprintf(out, cap, "%s", ownership_group);
    } else {
        url_registrable_domain(host ? host : "", out, cap);
    }
}

typedef struct { evidence_item_t it; char key[256]; int stance; } ev_item_t;

int evidence_evaluate(sqlite3 *db, const char *query,
                      const evidence_claim_t *extra, int n_extra,
                      evidence_result_t *out) {
    if (!out) return -1;
    memset(out, 0, sizeof *out);
    if (!db) return 0;

    const char *p = sp(db);
    char terms[16][64];
    int nt = tokenize(query ? query : "", terms, 16);

    ev_item_t *items = malloc(sizeof(ev_item_t) * 128);
    if (!items) return -1;
    int ni = 0;

    char sql[2048];
    snprintf(sql, sizeof sql,
        "SELECT c.text, pg.final_url, d.host, s.ownership_group, c.passage_id "
        "FROM %sclaim c "
        "JOIN %spage pg ON pg.id=c.page_id "
        "JOIN %slink l ON l.id=pg.link_id "
        "JOIN %ssource s ON s.id=l.source_id "
        "JOIN %sdomain d ON d.id=s.domain_id LIMIT 500",
        p, p, p, p, p);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db, sql, -1, &st, NULL) == SQLITE_OK) {
        while (ni < 128 && sqlite3_step(st) == SQLITE_ROW) {
            const char *text = (const char *)sqlite3_column_text(st, 0);
            const char *url = (const char *)sqlite3_column_text(st, 1);
            const char *host = (const char *)sqlite3_column_text(st, 2);
            const char *og = (const char *)sqlite3_column_text(st, 3);
            long long pid = sqlite3_column_int64(st, 4);
            if (overlap(text, terms, nt) <= 0) continue;
            ev_item_t *e = &items[ni++];
            memset(e, 0, sizeof *e);
            snprintf(e->it.text, sizeof e->it.text, "%s", text ? text : "");
            snprintf(e->it.host, sizeof e->it.host, "%s", host ? host : "");
            snprintf(e->it.url, sizeof e->it.url, "%s", url ? url : "");
            e->it.passage_id = pid;
            e->it.snapshot_id = 0;
            independence_key(host, og, e->key, sizeof e->key);
            e->stance = stance(text, terms, nt);
        }
        sqlite3_finalize(st);
    }

    for (int i = 0; i < n_extra && ni < 128; i++) {
        const evidence_claim_t *c = &extra[i];
        if (overlap(c->text, terms, nt) <= 0) continue;
        ev_item_t *e = &items[ni++];
        memset(e, 0, sizeof *e);
        snprintf(e->it.text, sizeof e->it.text, "%s", c->text);
        e->it.passage_id = c->passage_id;
        independence_key("", NULL, e->key, sizeof e->key);
        e->stance = stance(c->text, terms, nt);
    }

    char seen[128][256];
    int nseen = 0;
    for (int i = 0; i < ni; i++) {
        ev_item_t *e = &items[i];
        if (e->stance > 0) {
            int indep = 1;
            for (int s = 0; s < nseen; s++) if (strcmp(seen[s], e->key) == 0) { indep = 0; break; }
            if (indep && nseen < 128) snprintf(seen[nseen++], 256, "%s", e->key);
            e->it.independent = indep;
            if (out->n_support < 32) out->supporting[out->n_support++] = e->it;
            if (indep) out->independent_groups++;
        } else if (e->stance < 0) {
            if (out->n_contradict < 32) out->contradicting[out->n_contradict++] = e->it;
        }
    }

    free(items);
    out->contradictory = out->n_contradict > 0;
    out->sufficient = (out->independent_groups >= 2 && out->n_support >= 3 &&
                       !out->contradictory) ? 1 : 0;
    return 0;
}