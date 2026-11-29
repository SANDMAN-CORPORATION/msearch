#include "extract.h"
#include "evidence.h"
#include "relation.h"
#include <stdio.h>
#include <string.h>
#include <assert.h>

static int fails = 0;
#define CK(c) do { if(!(c)){printf("FAIL %d %s\n",__LINE__,#c);fails++;} } while(0)

int main(void) {
    /* links */
    char links[8][1024];
    const char *html = "<a href=\"https://a.test/x\">a</a><a href='/rel'>b</a>";
    int n = extract_links(html, links, 8);
    CK(n == 2);

    /* claims */
    char fp[17]; claim_fingerprint("The cat sat", fp);
    char fp2[17]; claim_fingerprint("the CAT sat!", fp2);
    CK(strcmp(fp, fp2) == 0);

    /* gate */
    CK(evidence_gate(3, 2, 2) == 1);
    CK(evidence_gate(2, 2, 2) == 0);

    /* simhash near-duplicate */
    uint64_t a = simhash("the quick brown fox jumps over the lazy dog");
    uint64_t b = simhash("the quick brown fox jumps over the lazy dog!");
    CK(is_near_duplicate(a, b, 3));

    printf(fails ? "test_m34: %d failures\n" : "test_m34: ok\n", fails);
    return fails ? 1 : 0;
}