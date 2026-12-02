#include "export.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *SQL_ROWS =
    "SELECT l.canonical_url, pg.title, pg.content_type, pg.bytes, p.ordinal, p.text "
    "FROM link l JOIN page pg ON pg.link_id=l.id JOIN passage p ON p.page_id=pg.id "
    "ORDER BY l.id, p.ordinal";

/* Append a collection filter (bound param) to a query that exposes page pg. */
static void coll_filter(const char *coll, char *buf, size_t cap, const char *base) {
    if (!coll || !coll[0]) { snprintf(buf, cap, "%s", base); return; }
    snprintf(buf, cap,
        "SELECT l.canonical_url, pg.title, pg.content_type, pg.bytes, p.ordinal, p.text "
        "FROM link l JOIN page pg ON pg.link_id=l.id JOIN passage p ON p.page_id=pg.id "
        "WHERE EXISTS (SELECT 1 FROM page_collection pc JOIN collection c ON c.id=pc.collection_id "
        "  WHERE pc.page_id=pg.id AND c.name=?) "
        "ORDER BY l.id, p.ordinal");
}

static void bind_coll(sqlite3_stmt *st, const char *coll) {
    if (coll && coll[0]) sqlite3_bind_text(st, 1, coll, -1, SQLITE_STATIC);
}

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

int export_csv_col(sqlite3 *h, const char *file, const char *coll) {
    FILE *f = fopen(file, "w");
    if (!f) return -1;
    fputs("url,title,content_type,bytes,ordinal,text\n", f);
    sqlite3_stmt *st = NULL;
    char sql[1024]; coll_filter(coll, sql, sizeof sql, SQL_ROWS);
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        bind_coll(st, coll);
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

int export_csv(sqlite3 *h, const char *file) { return export_csv_col(h, file, NULL); }

int export_md_col(sqlite3 *h, const char *file, const char *coll) {
    FILE *f = fopen(file, "w");
    if (!f) return -1;
    fputs("# msearch corpus report\n\n", f);
    sqlite3_stmt *st = NULL;
    char sql[1024]; coll_filter(coll, sql, sizeof sql, SQL_ROWS);
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        bind_coll(st, coll);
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

int export_md(sqlite3 *h, const char *file) { return export_md_col(h, file, NULL); }

typedef struct { char **v; size_t n, cap; } strvec;

static int sv_index(strvec *s, const char *u) {
    for (size_t i = 0; i < s->n; i++) if (strcmp(s->v[i], u) == 0) return (int)i;
    if (s->n == s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 64;
        char **p = realloc(s->v, nc * sizeof(char *));
        if (!p) return -1;
        s->v = p; s->cap = nc;
    }
    s->v[s->n] = strdup(u);
    return (int)s->n++;
}

int export_graph(sqlite3 *h, const char *file) {
    FILE *f = fopen(file, "w");
    if (!f) return -1;
    fputs("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
          "<graphml xmlns=\"http://graphml.graphdrawing.org/xmlns\">\n"
          " <graph id=\"msearch\" edgedefault=\"directed\">\n", f);
    strvec sv = {0};
    sqlite3_stmt *st = NULL;
    /* Collect distinct URLs from the real crawl graph. */
    if (sqlite3_prepare_v2(h, "SELECT src_url,dst_url FROM edge ORDER BY id", -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char *a = (const char *)sqlite3_column_text(st, 0);
            const char *b = (const char *)sqlite3_column_text(st, 1);
            if (a) sv_index(&sv, a);
            if (b) sv_index(&sv, b);
        }
        sqlite3_finalize(st);
    }
    for (size_t i = 0; i < sv.n; i++)
        fprintf(f, "  <node id=\"n%zu\"><data key=\"url\">%s</data></node>\n", i, sv.v[i]);
    int e = 0;
    if (sqlite3_prepare_v2(h, "SELECT src_url,dst_url FROM edge ORDER BY id", -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char *a = (const char *)sqlite3_column_text(st, 0);
            const char *b = (const char *)sqlite3_column_text(st, 1);
            int ia = a ? sv_index(&sv, a) : -1;
            int ib = b ? sv_index(&sv, b) : -1;
            if (ia >= 0 && ib >= 0)
                fprintf(f, "  <edge id=\"e%d\" source=\"n%d\" target=\"n%d\"/>\n", e++, ia, ib);
        }
        sqlite3_finalize(st);
    }
    for (size_t i = 0; i < sv.n; i++) free(sv.v[i]);
    free(sv.v);
    fputs(" </graph>\n</graphml>\n", f);
    fclose(f);
    return 0;
}

int export_bib_col(sqlite3 *h, const char *file, const char *coll) {
    FILE *f = fopen(file, "w");
    if (!f) return -1;
    sqlite3_stmt *st = NULL;
    const char *base =
        "SELECT l.canonical_url, pg.title FROM link l JOIN page pg ON pg.link_id=l.id "
        "GROUP BY l.id ORDER BY l.id";
    char sql[1024];
    if (coll && coll[0])
        snprintf(sql, sizeof sql,
            "SELECT l.canonical_url, pg.title FROM link l JOIN page pg ON pg.link_id=l.id "
            "WHERE EXISTS (SELECT 1 FROM page_collection pc JOIN collection c ON c.id=pc.collection_id "
            "  WHERE pc.page_id=pg.id AND c.name=?) GROUP BY l.id ORDER BY l.id");
    else
        snprintf(sql, sizeof sql, "%s", base);
    if (sqlite3_prepare_v2(h, sql, -1, &st, NULL) == SQLITE_OK) {
        bind_coll(st, coll);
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

int export_bib(sqlite3 *h, const char *file) { return export_bib_col(h, file, NULL); }