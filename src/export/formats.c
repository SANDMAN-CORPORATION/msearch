#include "export.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *SQL_ROWS =
    "SELECT l.canonical_url, pg.title, pg.content_type, pg.bytes, p.ordinal, p.text "
    "FROM link l JOIN page pg ON pg.link_id=l.id JOIN passage p ON p.page_id=pg.id "
    "ORDER BY l.id, p.ordinal";

static void csv_field(FILE *f, const char *s) {
    int quote = 0;
    for (const char *p = s ? s : ""; *p; p++) if (*p == ',' || *p == '"' || *p == '\n') { quote = 1; break; }
    if (quote) fputc('"', f);
    for (const char *p = s ? s : ""; *p; p++) {
        if (*p == '"') fputc('"', f);
        fputc(*p, f);
    }
    if (quote) fputc('"', f);
}

static void md_escape(FILE *f, const char *s) {
    for (const char *p = s ? s : ""; *p; p++) {
        if (*p == '\n') fputs(" ", f);
        else if (*p == '|') fputs("\\|", f);
        else fputc(*p, f);
    }
}

int export_csv(sqlite3 *h, const char *file) {
    FILE *f = fopen(file, "w");
    if (!f) return -1;
    fputs("url,title,content_type,bytes,ordinal,text\n", f);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, SQL_ROWS, -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            csv_field(f, (const char *)sqlite3_column_text(st, 0)); fputc(',', f);
            csv_field(f, (const char *)sqlite3_column_text(st, 1)); fputc(',', f);
            csv_field(f, (const char *)sqlite3_column_text(st, 2)); fputc(',', f);
            fprintf(f, "%d,", sqlite3_column_int(st, 3));
            fprintf(f, "%d,", sqlite3_column_int(st, 4));
            csv_field(f, (const char *)sqlite3_column_text(st, 5));
            fputc('\n', f);
        }
        sqlite3_finalize(st);
    }
    fclose(f);
    return 0;
}

int export_md(sqlite3 *h, const char *file) {
    FILE *f = fopen(file, "w");
    if (!f) return -1;
    fputs("# msearch corpus report\n\n", f);
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h, SQL_ROWS, -1, &st, NULL) == SQLITE_OK) {
        const char *last_url = NULL;
        char *cur = NULL;
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char *url = (const char *)sqlite3_column_text(st, 0);
            const char *title = (const char *)sqlite3_column_text(st, 1);
            int ord = sqlite3_column_int(st, 4);
            const char *text = (const char *)sqlite3_column_text(st, 5);
            if (!cur || strcmp(cur, url) != 0) {
                free(cur); cur = strdup(url ? url : "");
                fprintf(f, "\n## ");
                md_escape(f, title && title[0] ? title : url);
                fprintf(f, "\n<%s>\n\n", url ? url : "");
            }
            fprintf(f, "- [%d] ", ord); md_escape(f, text); fputc('\n', f);
        }
        free(cur);
        sqlite3_finalize(st);
    }
    fclose(f);
    return 0;
}

int export_graph(sqlite3 *h, const char *file) {
    FILE *f = fopen(file, "w");
    if (!f) return -1;
    fputs("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
          "<graphml xmlns=\"http://graphml.graphdrawing.org/xmlns\">\n"
          " <graph id=\"msearch\" edgedefault=\"directed\">\n", f);
    sqlite3_stmt *st = NULL;
    /* nodes = links; edges = page->link containment (as self-loop avoided) */
    if (sqlite3_prepare_v2(h, "SELECT id, canonical_url FROM link ORDER BY id", -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            fprintf(f, "  <node id=\"n%lld\"><data key=\"url\"></data></node>\n",
                    (long long)sqlite3_column_int64(st, 0));
        }
        sqlite3_finalize(st);
    }
    if (sqlite3_prepare_v2(h, "SELECT id, source_id FROM link ORDER BY id", -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            long long id = sqlite3_column_int64(st, 0);
            long long sid = sqlite3_column_int64(st, 1);
            fprintf(f, "  <edge id=\"e%lld\" source=\"n%lld\" target=\"n%lld\"/>\n", id, sid, id);
        }
        sqlite3_finalize(st);
    }
    fputs(" </graph>\n</graphml>\n", f);
    fclose(f);
    return 0;
}

int export_bib(sqlite3 *h, const char *file) {
    FILE *f = fopen(file, "w");
    if (!f) return -1;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h,
        "SELECT l.canonical_url, pg.title FROM link l JOIN page pg ON pg.link_id=l.id "
        "GROUP BY l.id ORDER BY l.id", -1, &st, NULL) == SQLITE_OK) {
        int n = 0;
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char *url = (const char *)sqlite3_column_text(st, 0);
            const char *title = (const char *)sqlite3_column_text(st, 1);
            fprintf(f, "@misc{msearch%d,\n  title = {%s},\n  url = {%s}\n}\n\n",
                    ++n, title && title[0] ? title : (url ? url : ""), url ? url : "");
        }
        sqlite3_finalize(st);
    }
    fclose(f);
    return 0;
}