#define _GNU_SOURCE
#include "evidence.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sqlite3.h>
#include <time.h>

void claim_fingerprint(const char *sentence, char out[17]) {
    unsigned long long h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)sentence; *p; p++) {
        unsigned char c = *p;
        if (isalnum(c)) { h ^= (unsigned char)tolower(c); h *= 1099511628211ULL; }
    }
    snprintf(out, 17, "%016llx", h);
}

/* Split text into trimmed sentences on . ! ? ; and newlines. */
static int split_sentences(const char *text, char out[][512], int max) {
    int n = 0;
    const char *p = text;
    while (*p && n < max) {
        while (*p && (isspace((unsigned char)*p) || *p == '.' || *p == '!' ||
                      *p == '?' || *p == ';')) p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != '.' && *p != '!' && *p != '?' && *p != ';' &&
               *p != '\n' && *p != '\r') p++;
        size_t l = (size_t)(p - s);
        /* trim trailing spaces */
        while (l > 0 && isspace((unsigned char)s[l - 1])) l--;
        if (l > 0) {
            if (l >= 512) l = 511;
            memcpy(out[n], s, l);
            out[n][l] = 0;
            n++;
        }
        if (*p == '.' || *p == '!' || *p == '?' || *p == ';') p++;
    }
    return n;
}

static int insert_claim(sqlite3 *db, long long page_id, long long passage_id,
                        const char *text, int ordinal) {
    char fp[17];
    claim_fingerprint(text, fp);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db,
        "INSERT OR IGNORE INTO claim(page_id,passage_id,fingerprint,text,ordinal,"
        "extraction_version,created_at) VALUES(?,?,?,?,?,1,?)",
        -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, page_id);
    sqlite3_bind_int64(st, 2, passage_id);
    sqlite3_bind_text(st, 3, fp, -1, SQLITE_STATIC);
    sqlite3_bind_text(st, 4, text, -1, SQLITE_STATIC);
    sqlite3_bind_int(st, 5, ordinal);
    sqlite3_bind_int64(st, 6, (long long)time(NULL));
    int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    return (rc == SQLITE_DONE && sqlite3_changes(db) > 0) ? 1 : 0;
}

int claims_extract_for_page(sqlite3 *db, long long page_id) {
    if (!db || page_id <= 0) return 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(db, "SELECT id, text FROM passage WHERE page_id=?",
                           -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, page_id);
    int added = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        long long pid = sqlite3_column_int64(st, 0);
        const char *txt = (const char *)sqlite3_column_text(st, 1);
        if (!txt) continue;
        char sents[64][512];
        int ns = split_sentences(txt, sents, 64);
        for (int i = 0; i < ns; i++) added += insert_claim(db, page_id, pid, sents[i], i + 1);
    }
    sqlite3_finalize(st);
    return added;
}

int claims_extract_inmemory(const char *const *passages, int n,
                            evidence_claim_t *out, int max) {
    int k = 0;
    for (int i = 0; i < n && k < max; i++) {
        if (!passages[i]) continue;
        char sents[64][512];
        int ns = split_sentences(passages[i], sents, 64);
        for (int j = 0; j < ns && k < max; j++) {
            evidence_claim_t *c = &out[k];
            memset(c, 0, sizeof *c);
            snprintf(c->text, sizeof c->text, "%s", sents[j]);
            claim_fingerprint(sents[j], c->fingerprint);
            c->passage_id = 0;
            c->page_id = 0;
            k++;
        }
    }
    return k;
}