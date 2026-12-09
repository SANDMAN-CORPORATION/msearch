#define _GNU_SOURCE
#include "guide.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static void write_file(const char *path, const char *content) {
    FILE *f = fopen(path, "w");
    if (f) { fputs(content, f); fclose(f); }
}

int main(void) {
    /* Isolate HOME. */
#ifdef _WIN32
    mkdir("mgtest");
    mkdir("mgtest/.msearch");
#else
    mkdir("mgtest", 0700);
    mkdir("mgtest/.msearch", 0700);
#endif
    char home[256];
    snprintf(home, sizeof home, "HOME=mgtest");
    putenv(home);

    /* Drop leftovers from a previous run so the "no file yet" checks below
       hold on re-runs (this test historically was not idempotent). */
    remove("mgtest/.msearch/config");

    ms_config_t c;
    CHECK(config_load(&c) == 0);          /* no file yet */
    char buf[128];
    CHECK(config_get("provider", buf, sizeof buf) == 0);

    /* Non-interactive guide must not block and must succeed. */
    CHECK(guide_run("mgtest/memory.db", 1) == 0);

    /* Write a config and parse it. */
    write_file("mgtest/.msearch/config",
               "provider=searxng\nsearxng_url=http://localhost:8080\nbrave_api_key=secret\n");
    CHECK(config_load(&c) == 1);
    CHECK(strcmp(c.provider, "searxng") == 0);
    CHECK(strcmp(c.searxng_url, "http://localhost:8080") == 0);
    CHECK(strcmp(c.brave_api_key, "secret") == 0);
    CHECK(config_get("provider", buf, sizeof buf) == 1);
    CHECK(strcmp(buf, "searxng") == 0);
    CHECK(config_get("missing", buf, sizeof buf) == 0);

    printf(fails ? "test_guide: %d failures\n" : "test_guide: ok\n", fails);
    return fails ? 1 : 0;
}