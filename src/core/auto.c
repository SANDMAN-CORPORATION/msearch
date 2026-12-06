#define _GNU_SOURCE
#include "auto.h"
#include "crawl.h"
#include "db.h"
#include "worker.h"
#include "ms_compat.h"
#include <curl/curl.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <unistd.h>
#endif

static void host_of(const char *url, char *out, size_t cap) {
    out[0] = 0;
    CURLU *u = curl_url();
    if (u && curl_url_set(u, CURLUPART_URL, url, 0) == CURLUE_OK) {
        char *h = NULL;
        if (curl_url_get(u, CURLUPART_HOST, &h, 0) == CURLUE_OK && h) {
            snprintf(out, cap, "%s", h);
            for (char *x = out; *x; x++) *x = (char)tolower((unsigned char)*x);
            curl_free(h);
        }
        curl_url_cleanup(u);
    }
}

#define STARTER_SEED "https://en.wikipedia.org/wiki/Main_Page"

static void trim(char *s) {
    size_t z = strlen(s);
    while (z && (s[z-1] == '\n' || s[z-1] == '\r' || s[z-1] == ' ' || s[z-1] == '\t')) s[--z] = 0;
}

static int push_seed(char out[][1024], int n, int max, const char *url) {
    if (n >= max) return n;
    for (int i = 0; i < n; i++) if (strcmp(out[i], url) == 0) return n;
    snprintf(out[n], 1024, "%s", url);
    return n + 1;
}

int auto_load_seeds(const char *seedfile, char out[][1024], int max) {
    if (max <= 0) return 0;
    const char *path = NULL;
    char homebuf[1024];
    if (seedfile && seedfile[0]) path = seedfile;
    else if (getenv("MSEARCH_SEEDS") && getenv("MSEARCH_SEEDS")[0]) path = getenv("MSEARCH_SEEDS");
    else {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            snprintf(homebuf, sizeof homebuf, "%s/.msearch/seeds.txt", home);
            FILE *hf = fopen(homebuf, "r");
            if (hf) { fclose(hf); path = homebuf; }
        }
    }
    int n = 0;
    if (path) {
        FILE *f = fopen(path, "r");
        if (f) {
            char line[2048];
            while (fgets(line, sizeof line, f) && n < max) {
                trim(line);
                if (line[0] && line[0] != '#') n = push_seed(out, n, max, line);
            }
            fclose(f);
        }
    }
    if (n == 0) n = push_seed(out, n, max, STARTER_SEED);
    return n;
}

int auto_spawn_worker(const char *mem_path) {
    (void)mem_path;
    if (worker_alive()) return 0;
#ifdef _WIN32
    return -1; /* no detached worker on Windows; caller drains inline */
#else
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        setsid();
        FILE *lf = fopen(".devx/crawl.lock", "w");
        if (lf) { fprintf(lf, "%d", (int)getpid()); fclose(lf); }
        crawl_drain(NULL, NULL, NULL, NULL);
        remove(".devx/crawl.lock");
        _exit(0);
    }
    return 0;
#endif
}

int auto_seed(const char *mem_path, const char *seedfile, int inline_pages, int depth) {
    char seeds[64][1024];
    int n = auto_load_seeds(seedfile, seeds, 64);
    if (n <= 0) return -1;
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem_path, &db) != 0) return -1;
    for (int i = 0; i < n; i++) {
        char h[256]; host_of(seeds[i], h, sizeof h);
        frontier_enqueue_scoped(db, seeds[i], 0, 1000000.0, "host", h);
    }
    db_close(db);

    int processed = 0;
    if (inline_pages > 0) {
        crawl_cfg_t cfg;
        memset(&cfg, 0, sizeof cfg);
        cfg.max_depth = depth > 0 ? depth : 2;
        cfg.max_pages = inline_pages;
        cfg.workers = 4;
        cfg.scope = "host";
        processed = crawl_drain(&cfg, NULL, NULL, NULL);
    }
    auto_spawn_worker(mem_path);
    return processed >= 0 ? processed : 0;
}

int auto_crawl_url(const char *mem_path, const char *url, int depth, int max_pages) {
    crawl_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.max_depth = depth > 0 ? depth : 3;
    cfg.max_pages = max_pages > 0 ? max_pages : 200;
    cfg.workers = 6;
    cfg.scope = "host";
    int rc = crawl_site_ex(url, &cfg, NULL, NULL, NULL);
    auto_spawn_worker(mem_path);
    return rc;
}

int auto_crawl_url_nw(const char *mem_path, const char *url) {
    (void)mem_path;
    crawl_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.max_depth = 3;
    cfg.max_pages = 200;
    cfg.workers = 6;
    cfg.scope = "host";
    return crawl_site_ex(url, &cfg, NULL, NULL, NULL);
}