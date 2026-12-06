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

    /* XML: text nodes extracted. */
    const char *xml = "<root><item>a sufficiently long xml text node value here</item></root>";
    extract_result_t xr; int xs = -1; const char *xn = NULL;
    CHECK(extract_content_ex("application/xml", (const unsigned char *)xml, strlen(xml),
                             &xr, &xs, &xn) == 0);
    CHECK(xr.passage_count >= 1);
    CHECK(xs == 0);
    extract_result_free(&xr);

    /* CSV: each row becomes a passage. */
    const char *csv = "name,role\nAlice,long enough role description for a passage\n";
    extract_result_t cr; int cs = -1;
    CHECK(extract_content_ex("text/csv", (const unsigned char *)csv, strlen(csv),
                             &cr, &cs, NULL) == 0);
    CHECK(cr.passage_count >= 1);
    CHECK(cs == 0);
    extract_result_free(&cr);

    /* Plain text: paragraph extracted. */
    const char *txt = "a sufficiently long plain text line that becomes a passage\n";
    extract_result_t tr;
    CHECK(extract_content_ex("text/plain", (const unsigned char *)txt, strlen(txt),
                             &tr, NULL, NULL) == 0);
    CHECK(tr.passage_count >= 1);
    extract_result_free(&tr);

    /* PDF: unsupported status, no passages, raw preserved by caller. */
    extract_result_t pr; int ps = -1; const char *pn = NULL;
    CHECK(extract_content_ex("application/pdf", (const unsigned char *)"%PDF-1.4", 8,
                             &pr, &ps, &pn) == 0);
    CHECK(pr.passage_count == 0);
    CHECK(ps == 1);
    extract_result_free(&pr);

    /* Binary: binary status. */
    extract_result_t br; int bs = -1;
    CHECK(extract_content_ex("application/octet-stream", (const unsigned char *)"\x00\x01\x02", 3,
                             &br, &bs, NULL) == 0);
    CHECK(bs == 2);
    extract_result_free(&br);

    /* UTF-8: numeric entities above ASCII are preserved as UTF-8, not '?'. */
    const char *u8 = "<html><body><p>caf&#233; na&#239;ve &#x4e2d;&#x6587; text long enough for a passage here</p></body></html>";
    extract_result_t ur8;
    CHECK(extract_content("text/html", (const unsigned char *)u8, strlen(u8), &ur8) == 0);
    int sawUtf8 = 0, sawQuestion = 0;
    for (size_t i = 0; i < ur8.passage_count; i++) {
        if (strstr(ur8.passages[i], "caf\xC3\xA9")) sawUtf8 = 1;   /* café */
        if (strchr(ur8.passages[i], '?')) sawQuestion = 1;
    }
    CHECK(sawUtf8);
    CHECK(!sawQuestion);
    extract_result_free(&ur8);

    /* Links: relative hrefs are returned; non-navigational schemes are not. */
    const char *lh = "<a href='about'>a</a><a href='../x'>b</a>"
                     "<a href='mailto:a@b.c'>m</a><a href='#frag'>f</a>"
                     "<a href='/abs'>c</a>";
    char links[16][1024];
    int nl = extract_links(lh, links, 16);
    int sawAbout = 0, sawRel = 0, sawMailto = 0, sawFrag = 0, sawAbs = 0;
    for (int i = 0; i < nl; i++) {
        if (strcmp(links[i], "about") == 0) sawAbout = 1;
        if (strcmp(links[i], "../x") == 0) sawRel = 1;
        if (strncasecmp(links[i], "mailto:", 7) == 0) sawMailto = 1;
        if (links[i][0] == '#') sawFrag = 1;
        if (strcmp(links[i], "/abs") == 0) sawAbs = 1;
    }
    CHECK(sawAbout);
    CHECK(sawRel);
    CHECK(sawAbs);
    CHECK(!sawMailto);
    CHECK(!sawFrag);

    printf(fails ? "test_extract: %d failures\n" : "test_extract: ok\n", fails);
    return fails ? 1 : 0;
}