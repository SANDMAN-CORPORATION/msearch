#define _GNU_SOURCE
#include "auto.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define SETENV(k, v) _putenv_s(k, v)
#define UNSETENV(k)  _putenv_s(k, "")
#else
#define SETENV(k, v) setenv(k, v, 1)
#define UNSETENV(k)  unsetenv(k)
#endif

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(void) {
    char seeds[64][1024];

    /* No seed file / env -> built-in starter seed. */
    SETENV("MSEARCH_SEEDS", "msearch_no_such_seeds_file.txt");
    int n = auto_load_seeds(NULL, seeds, 64);
    CK(n >= 1, "starter seed when none configured");

    /* Explicit file -> 2 seeds, order preserved. */
    FILE *f = fopen("msearch_test_seeds.txt", "w");
    fputs("https://a.example/1\nhttps://b.example/2\n", f);
    fclose(f);
    n = auto_load_seeds("msearch_test_seeds.txt", seeds, 64);
    CK(n == 2, "load 2 seeds from file");
    CK(strcmp(seeds[0], "https://a.example/1") == 0, "seed order preserved");
    remove("msearch_test_seeds.txt");
    UNSETENV("MSEARCH_SEEDS");

    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_seeds: ok\n");
    return 0;
}