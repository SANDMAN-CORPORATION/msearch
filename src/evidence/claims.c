#include "evidence.h"
#include <ctype.h>
#include <stdio.h>

void claim_fingerprint(const char *sentence, char out[17]) {
    unsigned long long h = 1469598103934665603ULL;
    for (const unsigned char *p = (const unsigned char *)sentence; *p; p++) {
        unsigned char c = *p;
        if (isalnum(c)) { h ^= (unsigned char)tolower(c); h *= 1099511628211ULL; }
        /* non-alnum ignored: fingerprint is order-preserving over alnum chars */
    }
    snprintf(out, 17, "%016llx", h);
}