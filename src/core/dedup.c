#define _GNU_SOURCE
#include "dedup.h"
#include "relation.h"
#include "db.h"
#include "ms_compat.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#ifdef HAVE_ZLIB
#include <zlib.h>
#endif

#define MINHASH_NUM 64
#define MINHASH_BANDS 16
#define MINHASH_ROWS 4
#define JHASH_THRESHOLD 0.8

static unsigned int mix32(unsigned int h) {
    h ^= h >> 16; h *= 0x7feb352dU; h ^= h >> 15; h *= 0x846ca68bU; h ^= h >> 16;
    return h;
}

static unsigned int shingle_hash(const char *s, size_t len, int seed) {
    unsigned int h = 2166136261U ^ (unsigned int)seed;
    for (size_t i = 0; i < len; i++) { h ^= (unsigned char)s[i]; h *= 16777619U; }
    return mix32(h);
}

int minhash_signature(const char *text, unsigned int **out, int num_hashes) {
    if (!text || !out || num_hashes <= 0) return 0;
    unsigned int *sig = malloc((size_t)num_hashes * sizeof(unsigned int));
    if (!sig) return 0;
    for (int i = 0; i < num_hashes; i++) sig[i] = 0xffffffffU;
    /* 5-word shingles */
    const char *words[256]; size_t wl[256]; int nw = 0;
    const char *p = text;
    while (*p && nw < 256) {
        while (*p && !isalnum((unsigned char)*p)) p++;
        if (!*p) break;
        const char *s = p;
        while (*p && isalnum((unsigned char)*p)) p++;
        words[nw] = s; wl[nw] = (size_t)(p - s); nw++;
    }
    if (nw == 0) { free(sig); return 0; }
    int k = 5;
    if (nw < k) k = nw;   /* short doc: one whole-document shingle (distinct signatures) */
    for (int i = 0; i + k <= nw; i++) {
        char sh[512]; size_t o = 0;
        for (int j = 0; j < k; j++) {
            for (size_t z = 0; z < wl[i + j] && o + 1 < sizeof sh; z++) sh[o++] = words[i + j][z];
            if (j + 1 < k) sh[o++] = ' ';
        }
        sh[o] = 0;
        for (int h = 0; h < num_hashes; h++) {
            unsigned int v = shingle_hash(sh, o, h);
            if (v < sig[h]) sig[h] = v;
        }
    }
    *out = sig;
    return num_hashes;
}

int minhash_bands(const unsigned int *sig, int num_hashes, int bands, int rows,
                  int *out_buckets) {
    if (!sig || !out_buckets || bands <= 0 || rows <= 0) return 0;
    for (int b = 0; b < bands; b++) {
        unsigned int h = 2166136261U ^ (unsigned int)b;
        for (int r = 0; r < rows; r++) {
            int idx = b * rows + r;
            if (idx >= num_hashes) break;
            h ^= sig[idx]; h *= 16777619U;
        }
        out_buckets[b] = (int)mix32(h);
    }
    return bands;
}

static int coll_exists(sqlite3 *h, long long page_id, const char *coll) {
    if (!coll || !coll[0]) return 1;
    sqlite3_stmt *st = NULL;
    int ok = 0;
    if (sqlite3_prepare_v2(h,
        "SELECT 1 FROM page_collection pc JOIN collection c ON c.id=pc.collection_id "
        "WHERE pc.page_id=? AND c.name=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_int64(st, 1, page_id);
        sqlite3_bind_text(st, 2, coll, -1, SQLITE_STATIC);
        ok = (sqlite3_step(st) == SQLITE_ROW);
        sqlite3_finalize(st);
    }
    return ok;
}

int dedup_check(sqlite3 *h, const char *text, const char *host, const char *coll) {
    if (!h || !text) return 0;
    /* Token-less text (e.g. extraction yielded no passages) has simhash 0,
       which sits at hamming distance 0 from every other such page — they
       would all be dropped as "duplicates". Never dedup on empty text. */
    int any = 0;
    for (const char *p = text; *p; p++)
        if (isalnum((unsigned char)*p)) { any = 1; break; }
    if (!any) return 0;
    /* SimHash near-dup against same-host pages. */
    uint64_t sh = simhash(text);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h,
        "SELECT p.simhash FROM page p JOIN link l ON l.id=p.link_id "
        "JOIN source s ON s.id=l.source_id JOIN domain d ON d.id=s.domain_id "
        "WHERE d.host=? AND p.simhash IS NOT NULL AND p.simhash<>'' "
        "AND (?2 IS NULL OR ?2='' OR EXISTS (SELECT 1 FROM page_collection pc JOIN collection c ON c.id=pc.collection_id WHERE pc.page_id=p.id AND c.name=?2)) "
        "LIMIT 200", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, host ? host : "", -1, SQLITE_STATIC);
        sqlite3_bind_text(st, 2, coll, -1, SQLITE_STATIC);
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char *hex = (const char *)sqlite3_column_text(st, 0);
            if (hex) {
                uint64_t other = strtoull(hex, NULL, 16);
                if (is_near_duplicate(sh, other, 3)) { sqlite3_finalize(st); return 1; }
            }
        }
        sqlite3_finalize(st);
    }
    /* MinHash-LSH candidate check. */
    unsigned int *sig = NULL;
    int nh = minhash_signature(text, &sig, MINHASH_NUM);
    if (nh > 0) {
        int buckets[MINHASH_BANDS];
        int nb = minhash_bands(sig, nh, MINHASH_BANDS, MINHASH_ROWS, buckets);
        for (int b = 0; b < nb; b++) {
            if (sqlite3_prepare_v2(h,
                "SELECT page_id FROM minhash_band WHERE band=? AND bucket=? LIMIT 50",
                -1, &st, NULL) != SQLITE_OK) break;
            sqlite3_bind_int(st, 1, b);
            sqlite3_bind_int(st, 2, buckets[b]);
            while (sqlite3_step(st) == SQLITE_ROW) {
                long long pid = sqlite3_column_int64(st, 0);
                if (coll && coll[0] && !coll_exists(h, pid, coll)) continue;
                sqlite3_stmt *st2 = NULL;
                if (sqlite3_prepare_v2(h, "SELECT minhash FROM page WHERE id=?", -1, &st2, NULL) == SQLITE_OK) {
                    sqlite3_bind_int64(st2, 1, pid);
                    if (sqlite3_step(st2) == SQLITE_ROW) {
                        const unsigned char *blob = sqlite3_column_blob(st2, 0);
                        int blen = sqlite3_column_bytes(st2, 0);
                        if (blob && blen == nh * (int)sizeof(unsigned int)) {
                            const unsigned int *osig = (const unsigned int *)blob;
                            int same = 0;
                            for (int i = 0; i < nh; i++) if (sig[i] == osig[i]) same++;
                            if ((double)same / nh >= JHASH_THRESHOLD) { sqlite3_finalize(st2); sqlite3_finalize(st); free(sig); return 1; }
                        }
                    }
                    sqlite3_finalize(st2);
                }
            }
            sqlite3_finalize(st);
        }
        free(sig);
    }
    return 0;
}

void dedup_record(sqlite3 *h, long long page_id, const char *text) {
    if (!h || !text) return;
    char hex[17]; snprintf(hex, sizeof hex, "%016llx", (unsigned long long)simhash(text));
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, "UPDATE page SET simhash=? WHERE id=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, hex, -1, SQLITE_STATIC);
        sqlite3_bind_int64(st, 2, page_id);
        sqlite3_step(st); sqlite3_finalize(st);
    }
    unsigned int *sig = NULL;
    int nh = minhash_signature(text, &sig, MINHASH_NUM);
    if (nh > 0) {
        if (sqlite3_prepare_v2(h, "UPDATE page SET minhash=? WHERE id=?", -1, &st, NULL) == SQLITE_OK) {
            sqlite3_bind_blob(st, 1, sig, (int)(nh * sizeof(unsigned int)), SQLITE_STATIC);
            sqlite3_bind_int64(st, 2, page_id);
            sqlite3_step(st); sqlite3_finalize(st);
        }
        int buckets[MINHASH_BANDS];
        int nb = minhash_bands(sig, nh, MINHASH_BANDS, MINHASH_ROWS, buckets);
        for (int b = 0; b < nb; b++) {
            if (sqlite3_prepare_v2(h,
                "INSERT OR IGNORE INTO minhash_band(band,bucket,page_id) VALUES(?,?,?)",
                -1, &st, NULL) == SQLITE_OK) {
                sqlite3_bind_int(st, 1, b);
                sqlite3_bind_int(st, 2, buckets[b]);
                sqlite3_bind_int64(st, 3, page_id);
                sqlite3_step(st); sqlite3_finalize(st);
            }
        }
        free(sig);
    }
}

int dedup_strip_boilerplate(sqlite3 *h, long long page_id, const char *host, const char *coll) {
    if (!h) return 0;
    /* Count how many other pages (same host/collection) contain each passage text. */
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h,
        "SELECT id, text FROM passage WHERE page_id=?", -1, &st, NULL) != SQLITE_OK) return 0;
    sqlite3_bind_int64(st, 1, page_id);
    typedef struct { long long id; char text[2048]; int drop; } prow_t;
    prow_t rows[256]; int nr = 0;
    while (sqlite3_step(st) == SQLITE_ROW && nr < 256) {
        rows[nr].id = sqlite3_column_int64(st, 0);
        const char *t = (const char *)sqlite3_column_text(st, 1);
        snprintf(rows[nr].text, sizeof rows[nr].text, "%s", t ? t : "");
        rows[nr].drop = 0;
        nr++;
    }
    sqlite3_finalize(st);
    for (int i = 0; i < nr; i++) {
        if (!rows[i].text[0]) continue;
        sqlite3_stmt *c = NULL;
        char q[1024];
        if (coll && coll[0])
            snprintf(q, sizeof q,
                "SELECT COUNT(*) FROM passage p JOIN page pg ON pg.id=p.page_id "
                "JOIN link l ON l.id=pg.link_id JOIN source s ON s.id=l.source_id "
                "JOIN domain d ON d.id=s.domain_id "
                "WHERE p.text=? AND d.host=? AND p.page_id<>? "
                "AND EXISTS (SELECT 1 FROM page_collection pc JOIN collection c2 ON c2.id=pc.collection_id "
        "  WHERE pc.page_id=pg.id AND c2.name=?)");
        else
            snprintf(q, sizeof q,
                "SELECT COUNT(*) FROM passage p JOIN page pg ON pg.id=p.page_id "
                "JOIN link l ON l.id=pg.link_id JOIN source s ON s.id=l.source_id "
                "JOIN domain d ON d.id=s.domain_id "
                "WHERE p.text=? AND d.host=? AND p.page_id<>?");
        if (sqlite3_prepare_v2(h, q, -1, &c, NULL) == SQLITE_OK) {
            sqlite3_bind_text(c, 1, rows[i].text, -1, SQLITE_STATIC);
            sqlite3_bind_text(c, 2, host ? host : "", -1, SQLITE_STATIC);
            sqlite3_bind_int64(c, 3, page_id);
            if (coll && coll[0]) sqlite3_bind_text(c, 4, coll, -1, SQLITE_STATIC);
            if (sqlite3_step(c) == SQLITE_ROW) {
                int others = sqlite3_column_int(c, 0);
                if (others >= 2) rows[i].drop = 1; /* repeated boilerplate */
            }
            sqlite3_finalize(c);
        }
    }
    int kept = 0;
    for (int i = 0; i < nr; i++) {
        if (rows[i].drop) {
            /* Non-destructive: flag as boilerplate; keep passage + FTS row. */
            if (sqlite3_prepare_v2(h, "UPDATE passage SET boilerplate=1 WHERE id=?", -1, &st, NULL) == SQLITE_OK) {
                sqlite3_bind_int64(st, 1, rows[i].id);
                sqlite3_step(st);
                sqlite3_finalize(st);
            }
        } else kept++;
    }
    return kept;
}

long long compact_raw_body(sqlite3 *h, long long page_id) {
    if (!h) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, "SELECT raw_body, length(raw_body) FROM page WHERE id=?", -1, &st, NULL) != SQLITE_OK) return -1;
    sqlite3_bind_int64(st, 1, page_id);
    /* Copy the blob into owned memory BEFORE finalizing: SQLite owns the
       sqlite3_column_blob() pointer and it is invalid after finalize. */
    unsigned char *raw = NULL; int rawlen = 0;
    if (sqlite3_step(st) == SQLITE_ROW) {
        rawlen = sqlite3_column_bytes(st, 0);
        const void *blob = sqlite3_column_blob(st, 0);
        if (rawlen > 0 && blob) {
            raw = malloc((size_t)rawlen);
            if (!raw) { sqlite3_finalize(st); return -1; }
            memcpy(raw, blob, (size_t)rawlen);
        }
    }
    sqlite3_finalize(st);
    if (!raw || rawlen < 64) { free(raw); return 0; }
    /* Skip if already zlib-compressed (0x78 0x01/0x9c/0xda). */
    if (rawlen >= 2 && raw[0] == 0x78 && (raw[1] == 0x01 || raw[1] == 0x9c || raw[1] == 0xda)) { free(raw); return 0; }
#ifdef HAVE_ZLIB
    uLongf clen = compressBound((uLong)rawlen);
    unsigned char *cbuf = malloc(clen);
    if (!cbuf) { free(raw); return -1; }
    if (compress2(cbuf, &clen, raw, (uLong)rawlen, 9) != Z_OK) { free(cbuf); free(raw); return -1; }
    free(raw);
    if ((long long)clen >= rawlen) { free(cbuf); return 0; }
    if (sqlite3_prepare_v2(h, "UPDATE page SET raw_body=? WHERE id=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_blob(st, 1, cbuf, (int)clen, SQLITE_STATIC);
        sqlite3_bind_int64(st, 2, page_id);
        sqlite3_step(st); sqlite3_finalize(st);
    }
    free(cbuf);
    return (long long)rawlen - (long long)clen;
#else
    free(raw);
    return 0;
#endif
}