#include "relation.h"
#include <ctype.h>
#include <string.h>

static uint64_t fnv(const char *s, size_t n) {
    uint64_t h = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++) { h ^= (unsigned char)s[i]; h *= 1099511628211ULL; }
    return h;
}

uint64_t simhash(const char *text) {
    uint64_t v[64] = {0};
    const char *p = text;
    while (*p) {
        while (*p && !isalnum((unsigned char)*p)) p++;
        const char *s = p;
        while (*p && isalnum((unsigned char)*p)) p++;
        size_t len = (size_t)(p - s);
        if (len == 0) break;
        uint64_t h = fnv(s, len);
        for (int b = 0; b < 64; b++)
            if ((h >> b) & 1) v[b]++; else v[b]--;
    }
    uint64_t out = 0;
    for (int b = 0; b < 64; b++) if (v[b] > 0) out |= (1ULL << b);
    return out;
}

int hamming64(uint64_t a, uint64_t b) {
    uint64_t x = a ^ b; int n = 0;
    while (x) { n += (int)(x & 1); x >>= 1; }
    return n;
}

int is_near_duplicate(uint64_t a, uint64_t b, int threshold) {
    return hamming64(a, b) <= threshold;
}