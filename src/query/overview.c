#include "query.h"
#include "render.h"
#include "relation.h"
#include "extract.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* Return "mem." when the persistent corpus is attached, else "". */
static const char *sp(sqlite3 *h) {
    sqlite3_stmt *st = NULL;
    static char buf[8];
    buf[0] = 0;
    if (sqlite3_prepare_v2(h, "SELECT 1 FROM mem.link LIMIT 1", -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) snprintf(buf, sizeof buf, "mem.");
        sqlite3_finalize(st);
    }
    return buf;
}

static long long count(sqlite3 *h, const char *sql) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    long long n = -1;
    if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
    return n;
}

int cmd_stats(sqlite3 *h, FILE *out) {
    const char *p = sp(h);
    char sql[256];
    snprintf(sql, sizeof sql, "SELECT COUNT(*) FROM %slink", p);
    long long links = count(h, sql);
    snprintf(sql, sizeof sql, "SELECT COUNT(*) FROM %spage", p);
    long long pages = count(h, sql);
    snprintf(sql, sizeof sql, "SELECT COUNT(*) FROM %spassage", p);
    long long passages = count(h, sql);
    fprintf(out, "Corpus: %lld links · %lld pages · %lld passages\n", links, pages, passages);

    sqlite3_stmt *st = NULL;
    double vals[10]; char hosts[10][256]; int n = 0; double mx = 0;
    snprintf(sql, sizeof sql,
        "SELECT d.host, COUNT(*) c FROM %slink l JOIN %ssource s ON s.id=l.source_id "
        "JOIN %sdomain d ON d.id=s.domain_id GROUP BY d.host ORDER BY c DESC LIMIT 10", p, p, p);
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW && n < 10) {
            const char *host = (const char *)sqlite3_column_text(st, 0);
            double c = sqlite3_column_double(st, 1);
            snprintf(hosts[n], 256, "%s", host ? host : "?");
            vals[n] = c; if (c > mx) mx = c; n++;
        }
        sqlite3_finalize(st);
    }
    if (n > 0) {
        fprintf(out, "\nTop hosts:\n");
        char bar[256];
        for (int i = 0; i < n; i++) { bar_chart(hosts[i], vals[i], mx, 20, bar, sizeof bar); fprintf(out, "  %s\n", bar); }
    }

    double pv[64]; int np = 0;
    snprintf(sql, sizeof sql, "SELECT COUNT(*) FROM %spassage GROUP BY page_id ORDER BY page_id LIMIT 64", p);
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW && np < 64) pv[np++] = sqlite3_column_double(st, 0);
        sqlite3_finalize(st);
    }
    if (np > 0) { char spk[256]; sparkline(pv, np, spk, sizeof spk); fprintf(out, "\nPassages/page: %s\n", spk); }
    return 0;
}

int cmd_query(sqlite3 *h, const char *q, FILE *out) {
    const char *p = sp(h);
    char sql[1024];
    snprintf(sql, sizeof sql,
        "SELECT p.text, l.canonical_url FROM %spassage_fts f "
        "JOIN %spassage p ON p.id=f.rowid JOIN %spage pg ON pg.id=p.page_id "
        "JOIN %slink l ON l.id=pg.link_id WHERE %spassage_fts MATCH ? "
        "ORDER BY bm25(%spassage_fts) ASC, f.rowid ASC LIMIT 20", p,p,p,p,p,p);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) != SQLITE_OK) {
        fprintf(out, "query failed (empty MATCH or no FTS)\n");
        return 1;
    }
    sqlite3_bind_text(st, 1, q, -1, SQLITE_STATIC);
    int n = 0;
    while (sqlite3_step(st) == SQLITE_ROW) {
        const char *text = (const char *)sqlite3_column_text(st, 0);
        const char *url = (const char *)sqlite3_column_text(st, 1);
        fprintf(out, "%d. %s\n   %s\n", ++n, text ? text : "", url ? url : "");
    }
    sqlite3_finalize(st);
    if (n == 0) fprintf(out, "No matches.\n");
    return 0;
}

int cmd_graph(sqlite3 *h, FILE *out) {
    const char *p = sp(h);
    char sql[128];
    snprintf(sql, sizeof sql, "SELECT text FROM %spassage ORDER BY id", p);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) != SQLITE_OK) return 1;
    uint64_t hashes[512]; int nh = 0;
    while (sqlite3_step(st) == SQLITE_ROW && nh < 512) {
        const char *t = (const char *)sqlite3_column_text(st, 0);
        hashes[nh++] = simhash(t ? t : "");
    }
    sqlite3_finalize(st);
    int clusters = 0;
    for (int i = 0; i < nh; i++) {
        int in_cluster = 0;
        for (int j = 0; j < i; j++) if (is_near_duplicate(hashes[i], hashes[j], 3)) { in_cluster = 1; break; }
        if (!in_cluster) clusters++;
    }
    fprintf(out, "Passages: %d · near-duplicate clusters (hamming<=3): %d\n", nh, clusters);
    return 0;
}

/* Escape a collection name for safe single-quoted SQL embedding. */
static void sql_esc(const char *s, char *out, size_t cap) {
    size_t j = 0;
    for (const char *p = s ? s : ""; *p && j + 2 < cap; p++) {
        if (*p == '\'') out[j++] = '\'';
        out[j++] = *p;
    }
    out[j] = 0;
}

static const char *TYPE_NAME[] = {
    "html","json","other","xml","csv/tsv","text","pdf","binary"
};

/* Deterministic dataset profile (classifier + visualizer), no AI. */
int cmd_profile(sqlite3 *h, const char *coll, FILE *out) {
    const char *p = sp(h);
    char esc[256] = "", where[512] = "";
    if (coll && coll[0]) {
        sql_esc(coll, esc, sizeof esc);
        snprintf(where, sizeof where,
            " WHERE EXISTS (SELECT 1 FROM %spage_collection pc "
            "JOIN %scollection c ON c.id=pc.collection_id "
            "WHERE pc.page_id=pg.id AND c.name='%s')", p, p, esc);
    }
    char sql[1024];
    sqlite3_stmt *st = NULL;

    /* Counts. */
    long long pages = 0, passages = 0, bytes = 0;
    snprintf(sql, sizeof sql, "SELECT COUNT(*), COALESCE(SUM(pg.bytes),0) FROM %spage pg%s", p, where);
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) { pages = sqlite3_column_int64(st, 0); bytes = sqlite3_column_int64(st, 1); }
        sqlite3_finalize(st);
    }
    snprintf(sql, sizeof sql,
        "SELECT COUNT(*) FROM %spassage ps JOIN %spage pg ON pg.id=ps.page_id%s", p, p, where);
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        if (sqlite3_step(st) == SQLITE_ROW) passages = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    fprintf(out, "Profile%s: %lld pages · %lld passages · %lld bytes\n",
            coll && coll[0] ? " (collection)" : "", pages, passages, bytes);

    /* Content-type breakdown. */
    long long types[8] = {0};
    snprintf(sql, sizeof sql,
        "SELECT pg.content_type, COUNT(*) FROM %spage pg%s GROUP BY pg.content_type", p, where);
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char *ct = (const char *)sqlite3_column_text(st, 0);
            int b = extract_classify(ct);
            if (b < 0 || b > 7) b = 2;
            types[b] += sqlite3_column_int64(st, 1);
        }
        sqlite3_finalize(st);
    }
    long long tmax = 0;
    for (int i = 0; i < 8; i++) if (types[i] > tmax) tmax = types[i];
    if (tmax > 0) {
        fprintf(out, "\nContent types:\n");
        char bar[256];
        for (int i = 0; i < 8; i++) if (types[i] > 0) {
            bar_chart(TYPE_NAME[i], (double)types[i], (double)tmax, 20, bar, sizeof bar);
            fprintf(out, "  %s\n", bar);
        }
    }

    /* Host concentration. */
    double vals[10]; char hosts[10][256]; int n = 0; double mx = 0;
    snprintf(sql, sizeof sql,
        "SELECT d.host, COUNT(*) c FROM %spage pg JOIN %slink l ON l.id=pg.link_id "
        "JOIN %ssource s ON s.id=l.source_id JOIN %sdomain d ON d.id=s.domain_id%s "
        "GROUP BY d.host ORDER BY c DESC LIMIT 10", p, p, p, p, where);
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW && n < 10) {
            const char *host = (const char *)sqlite3_column_text(st, 0);
            double c = sqlite3_column_double(st, 1);
            snprintf(hosts[n], 256, "%s", host ? host : "?");
            vals[n] = c; if (c > mx) mx = c; n++;
        }
        sqlite3_finalize(st);
    }
    if (n > 0) {
        fprintf(out, "\nTop hosts:\n");
        char bar[256];
        for (int i = 0; i < n; i++) { bar_chart(hosts[i], vals[i], mx, 20, bar, sizeof bar); fprintf(out, "  %s\n", bar); }
    }

    /* Crawl timeline (pages per day). */
    double tv[64]; int nt = 0;
    snprintf(sql, sizeof sql,
        "SELECT strftime('%%Y-%%m-%%d', pg.fetched_at, 'unixepoch') d, COUNT(*) "
        "FROM %spage pg%s GROUP BY d ORDER BY d LIMIT 64", p, where);
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW && nt < 64) tv[nt++] = sqlite3_column_double(st, 1);
        sqlite3_finalize(st);
    }
    if (nt > 0) { char spk[256]; sparkline(tv, nt, spk, sizeof spk); fprintf(out, "\nCrawl timeline: %s\n", spk); }

    /* Near-duplicate clusters (whole corpus, simhash hamming<=3). */
    snprintf(sql, sizeof sql, "SELECT text FROM %spassage ORDER BY id", p);
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        uint64_t hashes[512]; int nh = 0;
        while (sqlite3_step(st) == SQLITE_ROW && nh < 512) {
            const char *t = (const char *)sqlite3_column_text(st, 0);
            hashes[nh++] = simhash(t ? t : "");
        }
        sqlite3_finalize(st);
        int clusters = 0;
        for (int i = 0; i < nh; i++) {
            int in_cluster = 0;
            for (int j = 0; j < i; j++) if (is_near_duplicate(hashes[i], hashes[j], 3)) { in_cluster = 1; break; }
            if (!in_cluster) clusters++;
        }
        fprintf(out, "\nNear-duplicate clusters (hamming<=3): %d of %d passages\n", clusters, nh);
    }

    /* Top terms (deterministic tokenizer over a passage sample). */
    {
        typedef struct { char t[32]; int c; } term_t;
        term_t terms[64]; int nt = 0;
        snprintf(sql, sizeof sql,
            "SELECT ps.text FROM %spassage ps JOIN %spage pg ON pg.id=ps.page_id%s LIMIT 400",
            p, p, where);
        if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
            while (sqlite3_step(st) == SQLITE_ROW) {
                const char *txt = (const char *)sqlite3_column_text(st, 0);
                for (const char *q = txt; *q;) {
                    while (*q && !isalnum((unsigned char)*q)) q++;
                    if (!*q) break;
                    const char *s = q;
                    while (*q && isalnum((unsigned char)*q)) q++;
                    size_t l = (size_t)(q - s);
                    if (l < 3 || l >= 32) continue;
                    char w[32]; memcpy(w, s, l); w[l] = 0;
                    for (char *x = w; *x; x++) *x = (char)tolower((unsigned char)*x);
                    int f = 0;
                    for (int i = 0; i < nt; i++) if (!strcmp(terms[i].t, w)) { terms[i].c++; f = 1; break; }
                    if (!f && nt < 64) { snprintf(terms[nt].t, 32, "%s", w); terms[nt].c = 1; nt++; }
                }
            }
            sqlite3_finalize(st);
        }
        for (int i = 0; i < nt; i++)
            for (int j = i + 1; j < nt; j++)
                if (terms[j].c > terms[i].c) { term_t tmp = terms[i]; terms[i] = terms[j]; terms[j] = tmp; }
        int show = nt < 15 ? nt : 15;
        if (show > 0) {
            double tmx = (double)terms[0].c;
            fprintf(out, "\nTop terms:\n");
            char bar[256];
            for (int i = 0; i < show; i++) { bar_chart(terms[i].t, (double)terms[i].c, tmx, 20, bar, sizeof bar); fprintf(out, "  %s\n", bar); }
        }
    }
    return 0;
}