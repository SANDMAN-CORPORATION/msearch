#include "tips.h"
#include <string.h>
#include <stdio.h>

static char *ring(int i) {
    static char bufs[4][512];
    return bufs[i & 3];
}

const char *tips_for(const char *action, const tips_stats_t *st) {
    if (!action) return NULL;
    if (strcmp(action, "empty") == 0)
        return "Nothing here yet — collect data with: msearch crawl <url>  or  msearch add <url>";
    if (strcmp(action, "add") == 0) {
        char *b = ring(0);
        snprintf(b, 512, "%ld pages · %ld hosts in your corpus — run `msearch stats` to profile it",
                 st ? st->pages : 0, st ? st->hosts : 0);
        return b;
    }
    if (strcmp(action, "crawl") == 0) {
        char *b = ring(1);
        snprintf(b, 512, "Crawl done: %ld pages · %ld hosts — `msearch stats` or `msearch export csv out.csv`",
                 st ? st->pages : 0, st ? st->hosts : 0);
        return b;
    }
    if (strcmp(action, "search") == 0)
        return "Refine with `msearch query \"<terms>\"` for exact FTS, or `msearch export json out.json` to analyze";
    if (strcmp(action, "export") == 0)
        return "Exported — load the CSV/JSON into pandas, R, or a notebook to explore the dataset";
    if (strcmp(action, "collections") == 0) {
        char *b = ring(2);
        snprintf(b, 512, "%d collection(s) — `msearch collections use <name>` to switch the active dataset",
                 st ? st->collections : 0);
        return b;
    }
    return NULL;
}

int tips_emit(FILE *out, const char *action, const tips_stats_t *st, int suppressed) {
    if (suppressed || !out) return 0;
    const char *t = tips_for(action, st);
    if (!t) return 0;
    fprintf(out, "  \xe2\x93\x98 %s\n", t); /* ⓘ */
    return 1;
}

int tips_lesson(const char *topic, FILE *out) {
    if (!out) return -1;
    if (!topic || !topic[0] || strcmp(topic, "overview") == 0) {
        fprintf(out,
            "Meta Seer lessons — each ends with a real command to run:\n"
            "  1. collect    msearch crawl https://example.com\n"
            "  2. search     msearch \"your question\"\n"
            "  3. organize   msearch collections new <name> && msearch collections use <name>\n"
            "  4. export     msearch export csv out.csv\n"
            "Run: msearch learn collect|search|organize|export\n");
        return 0;
    }
    if (strcmp(topic, "collect") == 0) {
        fprintf(out,
            "Lesson 1 — Collect\n"
            "  Crawling fills your Local Datasets (an offline corpus you own).\n"
            "  Try: msearch crawl https://example.com --depth 2 --max-pages 50\n"
            "  Then: msearch stats\n");
        return 0;
    }
    if (strcmp(topic, "search") == 0) {
        fprintf(out,
            "Lesson 2 — Search\n"
            "  Ask a question; Meta Seer plans queries, ranks results, and cites sources.\n"
            "  Try: msearch \"what is X\"\n"
            "  Exact keyword lookup: msearch query \"X Y\"\n");
        return 0;
    }
    if (strcmp(topic, "organize") == 0) {
        fprintf(out,
            "Lesson 3 — Organize\n"
            "  Collections are labels that group pages into datasets.\n"
            "  Try: msearch collections new research\n"
            "       msearch collections use research\n"
            "       msearch collections list\n");
        return 0;
    }
    if (strcmp(topic, "export") == 0) {
        fprintf(out,
            "Lesson 4 — Export\n"
            "  Turn your corpus into a dataset for pandas/R/notebooks.\n"
            "  Try: msearch export csv out.csv   (or json|md|bib)\n");
        return 0;
    }
    fprintf(out, "unknown lesson: %s (try: collect|search|organize|export)\n", topic);
    return 1;
}