#include <stdio.h>
#include <string.h>
#include "url.h"

static int fails = 0;
#define CK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL: %s\n", m); fails++; } } while (0)

static void expect_canon(const char *in, const char *want) {
    char out[2048];
    int rc = url_canonicalize(in, out, sizeof out);
    if (rc != 0) {
        fprintf(stderr, "FAIL canon('%s'): returned %d\n", in, rc);
        fails++; return;
    }
    if (strcmp(out, want) != 0) {
        fprintf(stderr, "FAIL canon('%s'): got '%s' want '%s'\n", in, out, want);
        fails++;
    }
}

static void expect_fail(const char *in) {
    char out[2048];
    int rc = url_canonicalize(in, out, sizeof out);
    if (rc == 0) {
        fprintf(stderr, "FAIL canon('%s'): expected failure, got '%s'\n", in, out);
        fails++;
    }
}

static void expect_invariant_no(const char *in, const char *forbidden) {
    char out[2048];
    int rc = url_canonicalize(in, out, sizeof out);
    if (rc != 0) {
        fprintf(stderr, "FAIL invariant('%s'): returned %d\n", in, rc);
        fails++; return;
    }
    if (strstr(out, forbidden) != NULL) {
        fprintf(stderr, "FAIL invariant('%s'): '%s' still contains '%s'\n",
                in, out, forbidden);
        fails++;
    }
}

static void test_normalization(void) {
    expect_canon("HTTPS://EXAMPLE.COM/Path", "https://example.com/Path");
    expect_canon("http://Example.COM/",      "http://example.com/");
    expect_canon("http://example.com:80/a",  "http://example.com/a");
    expect_canon("https://example.com:443/a","https://example.com/a");
    expect_canon("https://example.com:8443/a","https://example.com:8443/a");
    expect_canon("https://example.com/a#frag","https://example.com/a");
    expect_canon("https://example.com/a?b=1#frag","https://example.com/a?b=1");
}

static void test_tracking(void) {
    expect_canon("https://example.com/a?utm_source=x&b=1", "https://example.com/a?b=1");
    expect_canon("https://example.com/a?b=1&utm_source=x", "https://example.com/a?b=1");
    expect_canon("https://example.com/a?utm_source=x",     "https://example.com/a");
    expect_canon("https://example.com/a?gclid=g&fbclid=f&b=2",
                 "https://example.com/a?b=2");
    expect_canon("https://example.com/a?keep=1&utm_medium=m&keep2=2",
                 "https://example.com/a?keep=1&keep2=2");
}

static void test_invariants(void) {
    /* libcurl version behaviour on dot segments varies; assert the
       invariant (no "/../" or "/./" survives) rather than a fixed string. */
    expect_invariant_no("https://example.com/a/../b", "/../");
    expect_invariant_no("https://example.com/a/./b",  "/./");
}

static void test_invalid(void) {
    expect_fail("ftp://example.com/");
    expect_fail("file:///etc/passwd");
    expect_fail("not a url");
    expect_fail("");
}

static void expect_resolve(const char *base, const char *rel, const char *want) {
    char out[2048];
    int rc = url_resolve(base, rel, out, sizeof out);
    if (rc != 0) {
        fprintf(stderr, "FAIL resolve('%s','%s'): returned %d\n", base, rel, rc);
        fails++; return;
    }
    if (strcmp(out, want) != 0) {
        fprintf(stderr, "FAIL resolve('%s','%s'): got '%s' want '%s'\n", base, rel, out, want);
        fails++;
    }
}

static void test_resolve(void) {
    expect_resolve("https://example.com/dir/page", "about",  "https://example.com/dir/about");
    expect_resolve("https://example.com/dir/page", "./b",    "https://example.com/dir/b");
    expect_resolve("https://example.com/dir/page", "../a",   "https://example.com/a");
    expect_resolve("https://example.com/dir/page", "/abs",   "https://example.com/abs");
    expect_resolve("https://example.com/dir/page", "//other.test/x", "https://other.test/x");
    expect_resolve("https://example.com/dir/page", "?q=1",   "https://example.com/dir/page?q=1");
}

int main(void) {
    test_normalization();
    test_tracking();
    test_invariants();
    test_invalid();
    test_resolve();
    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    printf("url tests passed\n");
    return 0;
}