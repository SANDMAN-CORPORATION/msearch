#include <stdio.h>
#include <string.h>
#include "search_provider.h"

static int fails = 0;
#define CK(c, m) do { if (!(c)) { fprintf(stderr, "FAIL: %s\n", m); fails++; } } while (0)

static void t_match(void) {
    CK( search_host_matches("example.com","example.com"),      "exact");
    CK( search_host_matches("example.com","docs.example.com"), "subdomain");
    CK( search_host_matches("example.com","www.example.com"),  "www");
    CK(!search_host_matches("example.com","notexample.com"),   "sibling non-match");
    CK(!search_host_matches("example.com","example.com.evil"), "trailing");
    CK(!search_host_matches("example.com","com"),              "tld only");
    CK(!search_host_matches("example.com",""),                 "empty host");
    CK(!search_host_matches("",           "example.com"),      "empty pattern");
    CK( search_host_matches("EXAMPLE.COM","docs.example.com"), "case pattern");
    CK( search_host_matches("example.com","DOCS.EXAMPLE.COM"), "case host");
}
static void t_include(void) {
    const char *inc[] = {"example.com","wasi.dev"};
    CK( search_host_allowed("example.com",     inc,2,NULL,0),"incl exact");
    CK( search_host_allowed("docs.example.com",inc,2,NULL,0),"incl sub");
    CK( search_host_allowed("wasi.dev",        inc,2,NULL,0),"incl second");
    CK(!search_host_allowed("other.test",      inc,2,NULL,0),"incl reject");
}
static void t_exclude(void) {
    const char *exc[] = {"spam.test","example.com"};
    CK(!search_host_allowed("example.com",     NULL,0,exc,2),"excl exact");
    CK(!search_host_allowed("docs.example.com",NULL,0,exc,2),"excl sub");
    CK( search_host_allowed("good.test",       NULL,0,exc,2),"excl pass");
}
static void t_both(void) {
    const char *inc[] = {"example.com","other.test"};
    const char *exc[] = {"spam.example.com"};
    CK( search_host_allowed("example.com",     inc,2,exc,1),"incl, not excl");
    CK(!search_host_allowed("spam.example.com",inc,2,exc,1),"excl wins");
    CK(!search_host_allowed("unrelated.test",  inc,2,exc,1),"not in include");
}
static void t_empty(void) {
    CK( search_host_allowed("anything",        NULL,0,NULL,0),"no filter");
    CK( search_host_allowed("docs.example.com",NULL,0,NULL,0),"no filter sub");
}
int main(void) {
    t_match(); t_include(); t_exclude(); t_both(); t_empty();
    if (fails) { fprintf(stderr,"%d failure(s)\n",fails); return 1; }
    printf("native filter tests passed\n");
    return 0;
}