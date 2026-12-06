#include "url.h"
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

static void expect_reg(const char *host, const char *want) {
    char d[256];
    url_registrable_domain(host, d, sizeof d);
    if (strcmp(d, want) != 0) {
        printf("FAIL reg('%s'): got '%s' want '%s'\n", host, d, want);
        fails++;
    }
}

int main(void) {
    expect_reg("example.com", "example.com");
    expect_reg("www.example.com", "example.com");
    expect_reg("www.example.co.uk", "example.co.uk");
    expect_reg("a.b.co.in", "b.co.in");
    expect_reg("localhost", "localhost");
    expect_reg("unknown", "unknown");
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_domain: ok\n");
    return 0;
}