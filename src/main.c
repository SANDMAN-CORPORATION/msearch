#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <signal.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <curl/curl.h>
#include <sqlite3.h>
#include "ms_log.h"
#include "cli.h"
#include "db.h"
#include "search_provider.h"
#include "fetch.h"
#include "extract.h"
#include "server.h"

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
        char h[256] = {0}, pth[1024] = {0};
        if (curl_url_get(u, CURLUPART_HOST, h, sizeof h, 0) == CURLUE_OK) {
            snprintf(host, sizeof host, "%s", h);
            for (char *x = host; *x; x++) *x = (char)tolower((unsigned char)*x);
        }
        if (curl_url_get(u, CURLUPART_PATH, pth, sizeof pth, 0) == CURLUE_OK) {
            if (pth[0] == '/' && pth[1]) {
                const char *seg = pth + 1;
                const char *slash = strchr(seg, '/');
                size_t sl = slash ? (size_t)(slash - seg) : strlen(seg);
                if (sl > 0 && sl < sizeof path_key) { memcpy(path_key, seg, sl); path_key[sl] = 0; }
            }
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

int main(int argc, char **argv) {
    ms_log_init();
    signal(SIGINT, on_sigint);
    signal(SIGPIPE, SIG_IGN);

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
        fprintf(stderr, "msearch: fatal: unknown provider "
                        "(MSEARCH_PROVIDER must be native, local, stub, brave, or searxng)\n");
        db_close(db);
        curl_global_cleanup();
        return 1;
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

    int rc;
    if (argc > 1) {
        char buf[4096]; buf[0] = 0;
        for (int i = 1; i < argc; i++) {
            if (i > 1) strncat(buf, " ", sizeof buf - strlen(buf) - 1);
            strncat(buf, argv[i], sizeof buf - strlen(buf) - 1);
        }
        rc = cli_run_one(db, provider, buf, (volatile int *)&g_cancel);
    } else {
        rc = cli_run_loop(db, provider, (volatile int *)&g_cancel);
    }

    provider->close(provider);
    db_close(db);
    curl_global_cleanup();
    return rc ? 1 : 0;
}