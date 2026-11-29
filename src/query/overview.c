#include "query.h"
#include "render.h"
#include "relation.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static long long count(sqlite3 *h, const char *sql) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) != SQLITE_OK) return -1;
    long long n = -1;
    if (sqlite3_step(st) == SQLITE_ROW) n = sqlite3_column_int64(st, 0);
    sqlite3_finalize(st);
    return n;
}

int cmd_stats(sqlite3 *h, FILE *out) {
    long long links = count(h, "SELECT COUNT(*) FROM link");
    long long pages = count(h, "SELECT COUNT(*) FROM page");
    long long passages = count(h, "SELECT COUNT(*) FROM passage");
    fprintf(out, "Corpus: %lld links · %lld pages · %lld passages\n", links, pages, passages);

    /* Top hosts bar chart */
    sqlite3_stmt *st = NULL;
    double vals[10]; char hosts[10][256]; int n = 0; double mx = 0;
    if (sqlite3_prepare_v2(h,
        "SELECT d.host, COUNT(*) c FROM link l JOIN source s ON s.id=l.source_id "
        "JOIN domain d ON d.id=s.domain_id GROUP BY d.host ORDER BY c DESC LIMIT 10",
        -1, &st, NULL) == SQLITE_OK) {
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

    /* Timeline sparkline: passages per page */
    double pv[64]; int np = 0;
    if (sqlite3_prepare_v2(h, "SELECT COUNT(*) FROM passage GROUP BY page_id ORDER BY page_id LIMIT 64",
                           -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW && np < 64) pv[np++] = sqlite3_column_double(st, 0);
        sqlite3_finalize(st);
    }
    if (np > 0) { char sp[256]; sparkline(pv, np, sp, sizeof sp); fprintf(out, "\nPassages/page: %s\n", sp); }
    return 0;
}

int cmd_query(sqlite3 *h, const char *q, FILE *out) {
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h,
        "SELECT p.text, l.canonical_url FROM passage_fts f "
        "JOIN passage p ON p.id=f.rowid JOIN page pg ON pg.id=p.page_id "
        "JOIN link l ON l.id=pg.link_id WHERE passage_fts MATCH ? "
        "ORDER BY bm25(passage_fts) ASC, f.rowid ASC LIMIT 20",
        -1, &st, NULL) != SQLITE_OK) {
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
    /* SimHash near-duplicate clusters over passages. */
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, "SELECT text FROM passage ORDER BY id", -1, &st, NULL) != SQLITE_OK) return 1;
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