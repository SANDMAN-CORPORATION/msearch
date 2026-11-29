#include "extract.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

int main(void) {
    /* HTML: title + passages, script/style excluded. */
    const char *html =
        "<html><head><title> WASI &amp; Components </title>"
        "<style>.x{}</style></head><body>"
        "<script>var x=1;</script>"
        "<p>This is a sufficiently long paragraph about WASI components.</p>"
        "<p>Short</p>"
        "<div>Another block of text that is long enough to be a passage here.</div>"
        "</body></html>";
    extract_result_t er;
    CHECK(extract_content("text/html", (const unsigned char *)html, strlen(html), &er) == 0);
    CHECK(er.title && strstr(er.title, "WASI"));
    CHECK(er.passage_count >= 2);
    int sawScript = 0, sawShort = 0;
    for (size_t i = 0; i < er.passage_count; i++) {
        if (strstr(er.passages[i], "var x")) sawScript = 1;
        if (strcmp(er.passages[i], "Short") == 0) sawShort = 1;
    }
    CHECK(!sawScript);
    CHECK(!sawShort);
    extract_result_free(&er);

    /* JSON: string values extracted. */
    const char *js = "{\"a\":\"a long enough string value for a passage here\",\"b\":123}";
    extract_result_t jr;
    CHECK(extract_content("application/json", (const unsigned char *)js, strlen(js), &jr) == 0);
    CHECK(jr.passage_count >= 1);
    extract_result_free(&jr);

    /* Unsupported media: zero passages, no crash. */
    extract_result_t ur;
    CHECK(extract_content("image/png", (const unsigned char *)"\x89PNG", 4, &ur) == 0);
    CHECK(ur.passage_count == 0);
    extract_result_free(&ur);

    printf(fails ? "test_extract: %d failures\n" : "test_extract: ok\n", fails);
    return fails ? 1 : 0;
}