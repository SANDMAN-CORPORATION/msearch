#include "fetch.h"
#include <stdio.h>
#include <string.h>

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(void) {
    char e[128];
    CK(redirect_policy_check("a.test", "https", "a.test", 5, e, sizeof e) == 0, "same-host allowed");
    CK(redirect_policy_check("a.test", "https", "b.test", 5, e, sizeof e) != 0, "cross-host rejected");
    CK(redirect_policy_check("a.test", "ftp", "a.test", 5, e, sizeof e) != 0, "bad scheme rejected");
    CK(redirect_policy_check("a.test", "https", "", 5, e, sizeof e) != 0, "missing host rejected");
    CK(redirect_policy_check("a.test", "https", "a.test", 0, e, sizeof e) != 0, "count exhausted rejected");
    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_redirect: ok\n");
    return 0;
}