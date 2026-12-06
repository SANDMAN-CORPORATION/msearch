#include "fetch.h"
#include <stdio.h>

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(void) {
    const char *r = "User-agent: *\nDisallow: /private\n"
                    "User-agent: badbot\nDisallow: /\n";
    CK(robots_allowed(r, "/public", "goodbot") == 1, "allowed by default");
    CK(robots_allowed(r, "/private/x", "goodbot") == 0, "disallowed by * group");
    CK(robots_allowed(r, "/anything", "badbot") == 0, "badbot group disallows all");

    const char *r2 = "User-agent: *\nDisallow: /\nAllow: /public\n";
    CK(robots_allowed(r2, "/public/x", "x") == 1, "longest allow wins");
    CK(robots_allowed(r2, "/private", "x") == 0, "fallback disallow");

    const char *r3 = "User-agent: *\nDisallow: /*.php$\n";
    CK(robots_allowed(r3, "/a.php", "x") == 0, "end-anchor matches");
    CK(robots_allowed(r3, "/a.php/x", "x") == 1, "end-anchor does not match prefix");

    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_robots: ok\n");
    return 0;
}