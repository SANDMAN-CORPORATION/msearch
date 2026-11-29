#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "search_brave.h"

static int fails = 0;
#define CK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL: %s\n", m); fails++; } } while (0)

typedef struct {
    char url[8][512];
    char title[8][256];
    char snippet[8][512];
    int  rank[8];
    size_t n;
} collector_t;

static int collect(void *ctx, const search_result_t *r) {
    collector_t *c = ctx;
    if (c->n >= 8) return -1;
    snprintf(c->url[c->n],     sizeof c->url[0],     "%s", r->url ? r->url : "");
    snprintf(c->title[c->n],   sizeof c->title[0],   "%s", r->title ? r->title : "");
    snprintf(c->snippet[c->n], sizeof c->snippet[0], "%s", r->snippet ? r->snippet : "");
    c->rank[c->n] = r->provider_rank;
    c->n++;
    return 0;
}

static char *slurp(const char *path, size_t *len_out) {
    FILE *f = fopen(path, "rb");
    if (!f) { perror(path); return NULL; }
    fseek(f, 0, SEEK_END);
    long L = ftell(f);
    if (L < 0) { fclose(f); return NULL; }
    rewind(f);
    char *b = malloc((size_t)L + 1);
    if (!b) { fclose(f); return NULL; }
    size_t got = fread(b, 1, (size_t)L, f);
    b[got] = 0;
    fclose(f);
    if (len_out) *len_out = got;
    return b;
}

static void test_basic(void) {
    size_t len = 0;
    char *j = slurp("tests/fixtures/provider/brave_basic.json", &len);
    CK(j != NULL, "read basic fixture");
    if (!j) return;

    collector_t c; memset(&c, 0, sizeof c);
    size_t n = 0;
    int rc = brave_parse_response(j, len, collect, &c, &n);
    CK(rc == 0, "basic parses");
    CK(n == 3, "basic: 3 results");
    CK(c.n == 3, "basic: sink called 3 times");
    CK(strcmp(c.url[0], "https://example.com/one") == 0, "basic url[0]");
    CK(strcmp(c.title[0], "First Result") == 0, "basic title[0]");
    CK(c.rank[0] == 1 && c.rank[1] == 2 && c.rank[2] == 3, "basic ranks 1,2,3");
    CK(strcmp(c.snippet[2], "") == 0, "basic null description -> empty snippet");
    free(j);
}

static void test_empty(void) {
    size_t len = 0;
    char *j = slurp("tests/fixtures/provider/brave_empty.json", &len);
    CK(j != NULL, "read empty fixture");
    if (!j) return;
    collector_t c; memset(&c, 0, sizeof c);
    size_t n = 99;
    int rc = brave_parse_response(j, len, collect, &c, &n);
    CK(rc == 0, "empty parses");
    CK(n == 0, "empty: 0 results");
    CK(c.n == 0, "empty: sink not called");
    free(j);
}

static void test_malformed(void) {
    size_t len = 0;
    char *j = slurp("tests/fixtures/provider/brave_malformed.json", &len);
    CK(j != NULL, "read malformed fixture");
    if (!j) return;
    collector_t c; memset(&c, 0, sizeof c);
    size_t n = 0;
    int rc = brave_parse_response(j, len, collect, &c, &n);
    CK(rc != 0, "malformed rejected");
    free(j);
}

static void test_missing_fields(void) {
    size_t len = 0;
    char *j = slurp("tests/fixtures/provider/brave_missing_fields.json", &len);
    CK(j != NULL, "read missing_fields fixture");
    if (!j) return;
    collector_t c; memset(&c, 0, sizeof c);
    size_t n = 0;
    int rc = brave_parse_response(j, len, collect, &c, &n);
    CK(rc == 0, "missing_fields parses");
    /* Only entries with string title AND string url survive: "Good", "No desc". */
    CK(n == 2, "missing_fields: 2 valid results");
    CK(strcmp(c.title[0], "Good") == 0, "missing_fields first is Good");
    CK(strcmp(c.title[1], "No desc") == 0, "missing_fields second is No desc");
    CK(c.rank[0] == 1 && c.rank[1] == 2, "missing_fields ranks compact");
    free(j);
}

static void test_error_body(void) {
    size_t len = 0;
    char *j = slurp("tests/fixtures/provider/brave_error_429.json", &len);
    CK(j != NULL, "read error_429 fixture");
    if (!j) return;
    collector_t c; memset(&c, 0, sizeof c);
    size_t n = 0;
    int rc = brave_parse_response(j, len, collect, &c, &n);
    /* Well-formed JSON, no web.results -> success with 0 results. */
    CK(rc == 0, "error body parses as JSON");
    CK(n == 0, "error body: 0 results");
    free(j);
}

int main(void) {
    test_basic();
    test_empty();
    test_malformed();
    test_missing_fields();
    test_error_body();
    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    printf("provider tests passed\n");
    return 0;
}