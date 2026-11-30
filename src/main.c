#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <signal.h>
#include "ms_compat.h"
#include <curl/curl.h>
#include <sqlite3.h>
#include "ms_log.h"
#include "cli.h"
#include "db.h"
#include "search_provider.h"
#include "fetch.h"
#include "extract.h"
#include "server.h"
#include "export.h"
#include "query.h"
#include "url.h"
#include "tui.h"
#include "update.h"
#include "crawl.h"
#include "queue.h"
#include "report.h"
#include "worker.h"
#include "cache.h"
#include "errors.h"
#include "autofix.h"
#include "net.h"
#include "ollama.h"

static volatile sig_atomic_t g_cancel = 0;
static void on_sigint(int s) { (void)s; g_cancel = 1; }

static void ensure_dir(const char *p) {
    struct stat st;
    if (stat(p, &st) != 0) mkdir(p, 0700);
}

/* msearch add URL — fetch + extract + store into the corpus (RW). */
static int run_add(const char *mem_path, const char *url) {
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) {
        fprintf(stderr, "msearch: cannot open corpus read-write: %s\n", mem_path);
        return 1;
    }
    fetch_result_t fr;
    char err[256] = {0};
    long timeout = 15000;
    size_t max_bytes = 4u * 1024u * 1024u;
    const char *te = getenv("MSEARCH_FETCH_TIMEOUT_MS");
    if (te && *te) timeout = atol(te);
    const char *me = getenv("MSEARCH_FETCH_MAX_BYTES");
    if (me && *me) max_bytes = (size_t)strtoull(me, NULL, 10);

    if (fetch_url(url, &fr, timeout, max_bytes, (volatile int *)&g_cancel, err, sizeof err) != 0) {
        fprintf(stderr, "msearch add: fetch failed: %s\n", err);
        db_close(db);
        return 1;
    }
    if (g_cancel) { fetch_result_free(&fr); db_close(db); fprintf(stderr, "cancelled\n"); return 1; }

    extract_result_t er;
    if (extract_content(fr.content_type, fr.body, fr.body_len, &er) != 0) {
        fprintf(stderr, "msearch add: extraction failed\n");
        fetch_result_free(&fr); db_close(db); return 1;
    }

    /* host + first path segment for source grouping. */
    char host[256] = {0}, path_key[8] = "/";
    CURLU *u = curl_url();
    if (u && curl_url_set(u, CURLUPART_URL, fr.final_url, 0) == CURLUE_OK) {
        char *h = NULL, *pth = NULL;
        if (curl_url_get(u, CURLUPART_HOST, &h, 0) == CURLUE_OK && h) {
            snprintf(host, sizeof host, "%s", h);
            for (char *x = host; *x; x++) *x = (char)tolower((unsigned char)*x);
            curl_free(h);
        }
        if (curl_url_get(u, CURLUPART_PATH, &pth, 0) == CURLUE_OK && pth) {
            if (pth[0] == '/' && pth[1]) {
                const char *seg = pth + 1;
                const char *slash = strchr(seg, '/');
                size_t sl = slash ? (size_t)(slash - seg) : strlen(seg);
                if (sl > 0 && sl < sizeof path_key) { memcpy(path_key, seg, sl); path_key[sl] = 0; }
            }
            curl_free(pth);
        }
        curl_url_cleanup(u);
    }
    if (!host[0]) { fprintf(stderr, "msearch add: no host\n"); extract_result_free(&er); fetch_result_free(&fr); db_close(db); return 1; }

    corpus_page_t page;
    memset(&page, 0, sizeof page);
    page.canonical_url = fr.final_url;
    page.final_url = fr.final_url;
    page.title = er.title;
    page.status_code = (int)fr.status_code;
    page.content_type = fr.content_type;
    page.bytes = (long long)fr.body_len;
    page.content_hash = fr.content_hash;
    page.host = host;
    page.path_key = path_key;
    page.passages = (const char *const *)er.passages;
    page.passage_count = er.passage_count;

    int64_t page_id = 0;
    int ac = db_acquire_page(db, &page, &page_id);
    int ret;
    if (ac == 1) { printf("duplicate (no-op): %s\n", fr.final_url); ret = 0; }
    else if (ac == 0) { printf("stored page %lld: %s (%zu passages)\n", (long long)page_id, fr.final_url, er.passage_count); ret = 0; }
    else { fprintf(stderr, "msearch add: db write failed\n"); ret = 1; }

    extract_result_free(&er);
    fetch_result_free(&fr);
    db_close(db);
    return ret;
}

/* M5: explicit corpus management. */
static int run_admin(const char *mem_path, const char *cmd, const char *url, const char *arg) {
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) { fprintf(stderr, "cannot open corpus RW\n"); return 1; }
    sqlite3 *h = db_handle(db);
    char canon[1024];
    if (url_canonicalize(url, canon, sizeof canon) != 0) snprintf(canon, sizeof canon, "%s", url);
    char sql[2048]; char *err = NULL; int rc = 0;
    if (strcmp(cmd, "forget") == 0) {
        snprintf(sql, sizeof sql, "DELETE FROM link WHERE canonical_url='%s'", canon);
    } else if (strcmp(cmd, "recrawl") == 0) {
        snprintf(sql, sizeof sql,
            "UPDATE source SET recrawl=1 WHERE id=(SELECT source_id FROM link WHERE canonical_url='%s')", canon);
    } else if (strcmp(cmd, "promote") == 0) {
        snprintf(sql, sizeof sql,
            "UPDATE source SET preferred=1, authority=1.0, authority_source='user' "
            "WHERE id=(SELECT source_id FROM link WHERE canonical_url='%s')", canon);
    } else if (strcmp(cmd, "policy") == 0) {
        double w = arg && *arg ? atof(arg) : 1.0;
        snprintf(sql, sizeof sql,
            "UPDATE source SET user_weight=%.4f WHERE id=(SELECT source_id FROM link WHERE canonical_url='%s')", w, canon);
    }
    if (sqlite3_exec(h, sql, NULL, NULL, &err) != SQLITE_OK) {
        fprintf(stderr, "admin %s failed: %s\n", cmd, err ? err : "?"); sqlite3_free(err); rc = 1;
    } else {
        printf("%s %s ok\n", cmd, canon);
    }
    db_close(db);
    return rc;
}

/* Export the corpus (links + pages + passages) as JSON for data science. */
static void json_str(FILE *f, const char *s) {
    fputc('"', f);
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        if (*p == '"' || *p == '\\') { fputc('\\', f); fputc(*p, f); }
        else if (*p == '\n') fputs("\\n", f);
        else if (*p == '\r') fputs("\\r", f);
        else if (*p == '\t') fputs("\\t", f);
        else if (*p < 0x20) fprintf(f, "\\u%04x", *p);
        else fputc(*p, f);
    }
    fputc('"', f);
}

static int run_export(const char *mem_path, const char *file) {
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) { fprintf(stderr, "cannot open corpus\n"); return 1; }
    sqlite3 *h = db_handle(db);
    FILE *f = fopen(file, "w");
    if (!f) { fprintf(stderr, "cannot write %s\n", file); db_close(db); return 1; }
    fputs("[\n", f);
    sqlite3_stmt *st = NULL;
    int first = 1;
    if (sqlite3_prepare_v2(h,
        "SELECT l.canonical_url, pg.title, pg.content_type, pg.bytes, p.ordinal, p.text "
        "FROM link l JOIN page pg ON pg.link_id=l.id JOIN passage p ON p.page_id=pg.id "
        "ORDER BY l.id, p.ordinal", -1, &st, NULL) == SQLITE_OK) {
        while (sqlite3_step(st) == SQLITE_ROW) {
            const char *url = (const char *)sqlite3_column_text(st, 0);
            const char *title = (const char *)sqlite3_column_text(st, 1);
            const char *ct = (const char *)sqlite3_column_text(st, 2);
            int ord = sqlite3_column_int(st, 4);
            const char *text = (const char *)sqlite3_column_text(st, 5);
            if (!first) fputs(",\n", f);
            first = 0;
            fputs("{\"url\":", f); json_str(f, url);
            fputs(",\"title\":", f); json_str(f, title);
            fputs(",\"content_type\":", f); json_str(f, ct);
            fprintf(f, ",\"ordinal\":%d,\"text\":", ord); json_str(f, text);
            fputc('}', f);
        }
        sqlite3_finalize(st);
    }
    fputs("\n]\n", f);
    fclose(f);
    db_close(db);
    printf("exported corpus to %s\n", file);
    return 0;
}

static int use_color(void) {
    const char *t = getenv("TERM");
    return isatty(1) && t && strcmp(t, "dumb") != 0;
}

static int fail(const ms_error_t *e, int assume_yes) {
    ms_error_render(e);
    ms_autofix(e, assume_yes);
    return 1;
}

static void welcome(void) {
    int c = use_color();
    const char *C = c ? "\033[36m" : "", *B = c ? "\033[1m" : "", *R = c ? "\033[0m" : "";
    printf("\n");
    printf("  %s%s  Meta Search — local-first meta-search & web crawler%s\n", B, C, R);
    printf("  Search the Digital World, crawl sites, build Local Datasets for research.\n\n");
    printf("  Type a question and press Enter. Blank line or Ctrl-D exits.\n");
    printf("  %sCommands:%s /help  /stats  /add <url>  /export  /quit\n\n", B, R);
}

static void usage(void) {
    int c = use_color();
    const char *C = c ? "\033[36m" : "", *B = c ? "\033[1m" : "", *R = c ? "\033[0m" : "";
    printf("%s%sUSAGE%s\n", B, C, R);
    printf(
"Meta Search — local-first meta-search & web crawler (Sandman Corporation)\n\n"
"USAGE\n"
"  msearch                       full-screen app (menu, charts)\n"
"  msearch --cli                 classic developer CLI\n"
"  msearch \"question\"            one-shot: web search + rank\n"
"  msearch --json \"question\"     one-shot NDJSON (scripts)\n"
"  msearch --yes                 auto-confirm autofix (non-interactive)\n"
"  msearch add <url>             fetch a page into the corpus\n"
"  msearch crawl <url>           crawl a site (same-host) into Local Datasets\n"
"  msearch update                pull latest + rebuild\n"
"  msearch report                write a session report\n"
"  msearch serve [port]          local HTTP API (default 8765)\n"
"  msearch stats                 corpus overview (charts)\n"
"  msearch query \"<terms>\"        deterministic full-text search\n"
"  msearch graph                 near-duplicate clusters\n"
"  msearch export <fmt> <file>   export: md|json|csv|graph|bib\n"
"  msearch promote|policy|forget|recrawl <url> [arg]\n"
"  msearch doctor                environment check\n"
"  msearch help | version\n\n"
"Providers: MSEARCH_PROVIDER=web|ddg|native|stub|brave|searxng (default: web)\n"
"Modes:     Digital World (online) / Local Datasets (offline) — auto-detected\n"
"Corpus:    ~/.msearch/memory.db (override: MSEARCH_MEMORY)\n"
"Docs:      docs/USER_GUIDE.md\n");
}

int main(int argc, char **argv) {
    ms_log_init();
    signal(SIGINT, on_sigint);
#ifndef _WIN32
    signal(SIGPIPE, SIG_IGN);
#endif
    int assume_yes = 0;
    for (int i = 1; i < argc; i++) if (strcmp(argv[i], "--yes") == 0) assume_yes = 1;

    if (curl_global_init(CURL_GLOBAL_DEFAULT) != 0) {
        fprintf(stderr, "msearch: fatal: curl_global_init failed\n");
        return 1;
    }

    char mem_path[1024];
    const char *env = getenv("MSEARCH_MEMORY");
    if (env && env[0]) {
        snprintf(mem_path, sizeof mem_path, "%s", env);
    } else {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            char dir[1024];
            snprintf(dir, sizeof dir, "%s/.msearch", home);
            ensure_dir(dir);
            snprintf(mem_path, sizeof mem_path, "%s/memory.db", dir);
        } else {
            snprintf(mem_path, sizeof mem_path, "memory.db");
        }
    }

    if (db_memory_init(mem_path) != 0)
        LOGI("warning: memory init failed at %s\n", mem_path);

    /* Human-friendly: help / version / doctor. */
    if (argc >= 2 && (strcmp(argv[1],"help")==0 || strcmp(argv[1],"--help")==0 || strcmp(argv[1],"-h")==0)) {
        usage();
        curl_global_cleanup();
        return 0;
    }
    if (argc >= 2 && (strcmp(argv[1],"version")==0 || strcmp(argv[1],"--version")==0 || strcmp(argv[1],"-V")==0)) {
        printf("msearch 0.1.0 (Sandman Corporation)\n");
        curl_global_cleanup();
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1],"doctor")==0) {
        printf("msearch doctor\n");
        printf("  version:   0.1.0\n");
        printf("  platform:  %s\n",
#ifdef _WIN32
            "windows");
#else
            "posix");
#endif
        printf("  corpus:    %s\n", mem_path);
        printf("  provider:  %s\n", getenv("MSEARCH_PROVIDER") ? getenv("MSEARCH_PROVIDER") : "native (default)");
        printf("  model:     %s\n", getenv("MSEARCH_MODEL_URL") ? "configured" : "disabled (deterministic)");
        printf("  online:    %s\n", net_online() ? "yes (Digital World)" : "no (Local Datasets)");
        printf("  ollama:    %s\n", ollama_available() ? "available" : "not installed");
        printf("  worker:    %s · queue %d\n", worker_alive() ? "running" : "idle", queue_count());
        printf("  cache:     24h TTL in corpus\n");
        curl_global_cleanup();
        return 0;
    }
    /* No args + non-TTY: show usage instead of blocking on stdin. */
    if (argc < 2 && !isatty(0)) {
        usage();
        curl_global_cleanup();
        return 0;
    }

    /* msearch add URL — acquisition path (corpus RW), before session setup. */
    if (argc >= 2 && strcmp(argv[1], "add") == 0) {
        if (argc < 3) { fprintf(stderr, "usage: msearch add URL\n"); curl_global_cleanup(); return 1; }
        int rc = run_add(mem_path, argv[2]);
        curl_global_cleanup();
        return rc;
    }

    /* M5: explicit corpus management (RW). promote|policy|forget|recrawl <url> [arg]. */
    if (argc >= 2 && (strcmp(argv[1],"promote")==0 || strcmp(argv[1],"policy")==0 ||
                      strcmp(argv[1],"forget")==0 || strcmp(argv[1],"recrawl")==0)) {
        int rc = run_admin(mem_path, argv[1], argc >= 3 ? argv[2] : "", argc >= 4 ? argv[3] : "");
        curl_global_cleanup();
        return rc;
    }

    /* M8: local HTTP server. msearch serve [port]. */
    if (argc >= 2 && strcmp(argv[1], "serve") == 0) {
        int port = argc >= 3 ? atoi(argv[2]) : 8765;
        curl_global_cleanup();
        return http_serve(mem_path, port, (volatile int *)&g_cancel);
    }

    /* Export the corpus (data science + AI + human). msearch export <fmt> <file>. */
    if (argc >= 2 && strcmp(argv[1], "export") == 0) {
        if (argc < 4) { fprintf(stderr, "usage: msearch export <json|csv|md|graph|bib> <file>\n"); curl_global_cleanup(); return 1; }
        const char *fmt = argv[2];
        const char *file = argv[3];
        ms_db_t *db = NULL;
        if (db_corpus_open_rw(mem_path, &db) != 0) { fprintf(stderr, "cannot open corpus\n"); curl_global_cleanup(); return 1; }
        sqlite3 *h = db_handle(db);
        int rc;
        if (strcmp(fmt, "json") == 0) rc = run_export(mem_path, file);
        else if (strcmp(fmt, "csv") == 0) rc = export_csv(h, file);
        else if (strcmp(fmt, "md") == 0) rc = export_md(h, file);
        else if (strcmp(fmt, "graph") == 0) rc = export_graph(h, file);
        else if (strcmp(fmt, "bib") == 0) rc = export_bib(h, file);
        else { fprintf(stderr, "unknown format: %s\n", fmt); rc = 1; }
        db_close(db);
        curl_global_cleanup();
        if (rc == 0) printf("exported %s to %s\n", fmt, file);
        return rc;
    }

    /* Local deterministic queries + viz. msearch stats|query|graph. */
    if (argc >= 2 && (strcmp(argv[1],"stats")==0 || strcmp(argv[1],"query")==0 || strcmp(argv[1],"graph")==0)) {
        ms_db_t *db = NULL;
        if (db_corpus_open_rw(mem_path, &db) != 0) { fprintf(stderr, "cannot open corpus\n"); curl_global_cleanup(); return 1; }
        sqlite3 *h = db_handle(db);
        int rc;
        if (strcmp(argv[1],"stats")==0) rc = cmd_stats(h, stdout);
        else if (strcmp(argv[1],"graph")==0) rc = cmd_graph(h, stdout);
        else rc = cmd_query(h, argc >= 3 ? argv[2] : "", stdout);
        db_close(db);
        curl_global_cleanup();
        return rc;
    }

    ms_db_t *db = NULL;
    int mem_ok = 0;
    if (db_session_open(&db, mem_path, &mem_ok) != 0) {
        fprintf(stderr, "msearch: fatal: session db failed\n");
        curl_global_cleanup();
        return 1;
    }
    LOGI("memory.db = %s  (attached=%s)\n", mem_path, mem_ok ? "ro" : "unavailable");
    LOGI("session db = :memory:  (fresh)\n");

    /* M1 §41: provider created once per session. */
    search_provider_t *provider = search_provider_create(NULL, db);
    if (!provider) {
        ms_error_t e = { MS_ERR_PROVIDER, "provider", "unknown provider (MSEARCH_PROVIDER)", "set MSEARCH_PROVIDER=stub for offline", 1 };
        db_close(db);
        curl_global_cleanup();
        return fail(&e, assume_yes);
    }
    LOGI("provider = %s\n", provider->name);

    if (strcmp(provider->name, "brave") == 0) {
        const char *k = getenv("MSEARCH_BRAVE_API_KEY");
        if (!k || !k[0])
            fprintf(stderr,
                "msearch: MSEARCH_BRAVE_API_KEY not set; "
                "requests will fail with provider_unavailable. "
                "Set MSEARCH_PROVIDER=stub for offline mode.\n");
    }

    /* msearch crawl <url> — enqueue + background worker (same-host, depth 2, max 50). */
    if (argc >= 2 && strcmp(argv[1], "crawl") == 0) {
        const char *url = argc >= 3 ? argv[2] : "";
        if (!url[0]) { printf("usage: msearch crawl <url>\n"); curl_global_cleanup(); return 1; }
        queue_add(url);
#ifndef _WIN32
        pid_t pid = fork();
        if (pid == 0) {
            setsid();
            FILE *lf = fopen(".devx/crawl.lock", "w");
            if (lf) { fprintf(lf, "%d", (int)getpid()); fclose(lf); }
            worker_loop();
            remove(".devx/crawl.lock");
            _exit(0);
        }
        printf("queued %s (worker pid %d)\n", url, (int)pid);
#else
        worker_loop();
        printf("crawled %s\n", url);
#endif
        provider->close(provider); db_close(db); curl_global_cleanup();
        return 0;
    }

    /* msearch worker — drain the crawl queue in the foreground. */
    if (argc >= 2 && strcmp(argv[1], "worker") == 0) {
        int n = worker_loop();
        printf("worker processed %d item(s); remaining %d\n", n, queue_count());
        provider->close(provider); db_close(db); curl_global_cleanup();
        return 0;
    }

    /* msearch cache status|clear. */
    if (argc >= 2 && strcmp(argv[1], "cache") == 0) {
        if (argc >= 3 && strcmp(argv[2], "clear") == 0) { cache_clear(); printf("cache cleared\n"); }
        else printf("cache: stored in corpus (24h TTL). /cache clear to empty.\n");
        provider->close(provider); db_close(db); curl_global_cleanup();
        return 0;
    }

    /* msearch report — write a session report. */
    if (argc >= 2 && strcmp(argv[1], "report") == 0) {
        int rc = report_write("session", 0, 0, "default", "");
        printf(rc==0 ? "report written to .devx/reports/session.md\n" : "report failed\n");
        provider->close(provider); db_close(db); curl_global_cleanup();
        return rc;
    }

    /* msearch update — pull + rebuild. */
    if (argc >= 2 && strcmp(argv[1], "update") == 0) {
        const char *src = getenv("MSEARCH_SRC");
        char homedir[1024];
        if (!src || !src[0]) {
            const char *home = getenv("HOME");
            snprintf(homedir, sizeof homedir, "%s/msearch", home ? home : ".");
            src = homedir;
        }
        char out[1024];
        int rc = msearch_update(src, out, sizeof out);
        printf("%s\n", out);
        provider->close(provider); db_close(db); curl_global_cleanup();
        return rc;
    }

    /* Full-screen TUI: msearch app | --tui */
    if (argc >= 2 && (strcmp(argv[1], "app") == 0 || strcmp(argv[1], "--tui") == 0)) {
        int rc = tui_run(db, provider, (volatile int *)&g_cancel);
        provider->close(provider);
        db_close(db);
        curl_global_cleanup();
        if (rc == 0) return 0;
        /* fall through to classic on unsupported terminal */
    }

    /* --cli → classic loop; --json → NDJSON; default human. */
    int json = 0, cli = 0;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--json") == 0) json = 1;
        if (strcmp(argv[i], "--cli") == 0) cli = 1;
    }

    int rc;
    if (argc > 1 && !cli) {
        char buf[4096]; buf[0] = 0;
        int first = 1;
        for (int i = 1; i < argc; i++) {
            if (strcmp(argv[i], "--json") == 0 || strcmp(argv[i], "--cli") == 0) continue;
            if (!first) strncat(buf, " ", sizeof buf - strlen(buf) - 1);
            strncat(buf, argv[i], sizeof buf - strlen(buf) - 1);
            first = 0;
        }
        if (buf[0]) { rc = cli_run_one_ex(db, provider, buf, (volatile int *)&g_cancel, json); }
        else { if (isatty(0)) welcome(); rc = cli_run_loop_ex(db, provider, (volatile int *)&g_cancel, json); }
    } else if (cli) {
        if (isatty(0)) welcome();
        rc = cli_run_loop_ex(db, provider, (volatile int *)&g_cancel, json);
    } else {
        /* no args + TTY → full-screen TUI app */
        rc = tui_run(db, provider, (volatile int *)&g_cancel);
        if (rc != 0) { if (isatty(0)) welcome(); rc = cli_run_loop_ex(db, provider, (volatile int *)&g_cancel, json); }
    }

    provider->close(provider);
    db_close(db);
    curl_global_cleanup();
    return rc ? 1 : 0;
}