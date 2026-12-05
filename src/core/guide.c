#define _GNU_SOURCE
#include "guide.h"
#include "fetch.h"
#include "ms_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static void config_path(char *out, size_t cap) {
    const char *home = getenv("HOME");
    if (!home || !home[0]) home = getenv("USERPROFILE");
    if (home && home[0]) snprintf(out, cap, "%s/.msearch/config", home);
    else snprintf(out, cap, ".msearch/config");
}

static void ensure_dir(const char *path) {
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) { *slash = 0; mkdir(dir, 0700); }
}

int config_get(const char *key, char *out, size_t cap) {
    char path[1024]; config_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[512];
    size_t kl = strlen(key);
    int found = 0;
    while (fgets(line, sizeof line, f)) {
        char *nl = strpbrk(line, "\r\n"); if (nl) *nl = 0;
        if (strncmp(line, key, kl) == 0 && line[kl] == '=') {
            snprintf(out, cap, "%s", line + kl + 1);
            found = 1;
            break;
        }
    }
    fclose(f);
    return found;
}

int config_load(ms_config_t *out) {
    memset(out, 0, sizeof *out);
    char path[1024]; config_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    char line[512];
    while (fgets(line, sizeof line, f)) {
        char *nl = strpbrk(line, "\r\n"); if (nl) *nl = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const char *k = line, *v = eq + 1;
        if (strcmp(k, "provider") == 0) snprintf(out->provider, sizeof out->provider, "%s", v);
        else if (strcmp(k, "searxng_url") == 0) snprintf(out->searxng_url, sizeof out->searxng_url, "%s", v);
        else if (strcmp(k, "brave_api_key") == 0) snprintf(out->brave_api_key, sizeof out->brave_api_key, "%s", v);
    }
    fclose(f);
    return 1;
}

static int write_config(const ms_config_t *c) {
    char path[1024]; config_path(path, sizeof path);
    ensure_dir(path);
    FILE *f = fopen(path, "w");
    if (!f) return -1;
#ifdef _WIN32
    /* best-effort; Windows ignores mode */
#else
    chmod(path, 0600);
#endif
    if (c->provider[0]) fprintf(f, "provider=%s\n", c->provider);
    if (c->searxng_url[0]) fprintf(f, "searxng_url=%s\n", c->searxng_url);
    if (c->brave_api_key[0]) fprintf(f, "brave_api_key=%s\n", c->brave_api_key);
    fclose(f);
    return 0;
}

static int validate_searxng(const char *url) {
    char full[512];
    snprintf(full, sizeof full, "%s/search?q=test&format=json",
             url);
    fetch_result_t fr; char err[128] = {0};
    int rc = fetch_url(full, &fr, 8000, 1u * 1024u * 1024u, NULL, err, sizeof err);
    if (rc != 0) { fprintf(stderr, "  SearXNG not reachable: %s\n", err); return -1; }
    int ok = (fr.status_code == 200);
    fprintf(stderr, "  SearXNG %s (HTTP %ld)\n", ok ? "reachable" : "unexpected response", fr.status_code);
    fetch_result_free(&fr);
    return ok ? 0 : -1;
}

static void print_steps(void) {
    printf("\n  Optional web discovery (for finding seed URLs):\n");
    printf("    SearXNG (self-hosted, keyless):\n");
    printf("      docker run -d -p 8080:8080 searxng/searxng\n");
    printf("      export MSEARCH_SEARXNG_URL=http://localhost:8080\n");
    printf("    Brave Search API (key required):\n");
    printf("      export MSEARCH_BRAVE_API_KEY=...\n");
    printf("    Or stay local and seed the corpus directly:\n");
    printf("      msearch crawl <url>   /   msearch add <url>\n\n");
}

int guide_run(const char *mem_path, int assume_yes) {
    (void)mem_path;
    ms_config_t c;
    int existed = config_load(&c);
    printf("\n  msearch setup%s\n", existed ? " (config found)" : "");
    printf("  Meta Seer is a crawler-first research engine. Search runs over your\n");
    printf("  local corpus; the crawler builds it. Third-party search is optional.\n\n");

    if (assume_yes || !isatty(0)) {
        printf("  Non-interactive: using provider=%s\n\n",
               c.provider[0] ? c.provider : "native (default)");
        print_steps();
        return 0;
    }

    printf("  Choose a discovery mode:\n");
    printf("    1) Stay local (crawl seeds yourself)   [recommended]\n");
    printf("    2) Configure SearXNG (self-hosted)\n");
    printf("    3) Use Brave Search API (key)\n");
    printf("  [1]: ");
    fflush(stdout);

    char line[512];
    if (!fgets(line, sizeof line, stdin)) { print_steps(); return 0; }
    int choice = atoi(line);
    if (choice == 2) {
        printf("  SearXNG base URL (e.g. http://localhost:8080): ");
        fflush(stdout);
        if (fgets(line, sizeof line, stdin) && line[0] != '\n') {
            char *nl = strpbrk(line, "\r\n"); if (nl) *nl = 0;
            if (validate_searxng(line) == 0) {
                snprintf(c.searxng_url, sizeof c.searxng_url, "%s", line);
                snprintf(c.provider, sizeof c.provider, "searxng");
                write_config(&c);
                printf("  Saved. Run: export MSEARCH_PROVIDER=searxng MSEARCH_SEARXNG_URL=%s\n", c.searxng_url);
                return 0;
            }
        }
        print_steps();
        return 0;
    }
    if (choice == 3) {
        printf("  Brave API key: ");
        fflush(stdout);
        if (fgets(line, sizeof line, stdin) && line[0] != '\n') {
            char *nl = strpbrk(line, "\r\n"); if (nl) *nl = 0;
            if (line[0]) {
                snprintf(c.brave_api_key, sizeof c.brave_api_key, "%s", line);
                snprintf(c.provider, sizeof c.provider, "brave");
                write_config(&c);
                printf("  Saved to ~/.msearch/config (0600).\n");
                return 0;
            }
        }
        print_steps();
        return 0;
    }
    /* default: stay local */
    snprintf(c.provider, sizeof c.provider, "native");
    write_config(&c);
    printf("  Saved provider=native. Seed the corpus with: msearch crawl <url>\n");
    return 0;
}