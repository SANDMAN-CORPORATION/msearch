#include "fetch.h"
#include "ms_compat.h"
#include <stdio.h>
#include <string.h>

/* Returns 1 if the IPv4 address is NOT globally routable unicast. */
int ssrf_is_blocked_v4(unsigned int a) {
    unsigned int b1 = (a >> 24) & 0xff, b2 = (a >> 16) & 0xff, b3 = (a >> 8) & 0xff;
    if (a == 0x7f000001u) return 1;                 /* loopback */
    if (b1 == 10) return 1;                          /* RFC1918 */
    if (b1 == 172 && b2 >= 16 && b2 <= 31) return 1; /* RFC1918 */
    if (b1 == 192 && b2 == 168) return 1;            /* RFC1918 */
    if (b1 == 169 && b2 == 254) return 1;            /* link-local */
    if (b1 == 0) return 1;                           /* this network */
    if (b1 == 127) return 1;                         /* loopback range */
    if (b1 >= 224) return 1;                         /* multicast/reserved (224/4+) */
    if (b1 == 192 && b2 == 0 && b3 == 0) return 1;  /* 192.0.0.0/24 */
    if (b1 == 192 && b2 == 0 && b3 == 2) return 1;  /* TEST-NET-1 */
    if (b1 == 198 && (b2 == 18 || b2 == 19)) return 1; /* TEST-NET-2/3 */
    if (b1 == 198 && b2 == 51 && b3 == 100) return 1; /* TEST-NET-2 */
    if (b1 == 203 && b2 == 0 && b3 == 113) return 1; /* TEST-NET-3 */
    if (a == 0xffffffffu) return 1;                  /* broadcast */
    return 0;
}

/* Returns 1 if the IPv6 address is NOT globally routable unicast. */
int ssrf_is_blocked_v6(const struct in6_addr *a6) {
    /* IPv4-mapped IPv6 ::ffff:a.b.c.d */
    static const unsigned char v4mapped[12] = {0,0,0,0,0,0,0,0,0,0,0xff,0xff};
    if (memcmp(a6->s6_addr, v4mapped, 12) == 0) {
        unsigned int v4 = ((unsigned int)a6->s6_addr[12] << 24) |
                           ((unsigned int)a6->s6_addr[13] << 16) |
                           ((unsigned int)a6->s6_addr[14] << 8) |
                           ((unsigned int)a6->s6_addr[15]);
        return ssrf_is_blocked_v4(v4);
    }
    static const unsigned char lo[16] = {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1};
    static const unsigned char ll[16] = {0xfe,0x80,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
    if (memcmp(&a6->s6_addr, lo, 16) == 0) return 1; /* loopback */
    if (memcmp(&a6->s6_addr, ll, 2) == 0) return 1;  /* link-local fe80::/10 */
    if ((a6->s6_addr[0] & 0xfe) == 0xfc) return 1;   /* ULA fc00::/7 */
    if (a6->s6_addr[0] == 0xff) return 1;             /* multicast ff00::/8 */
    if (a6->s6_addr[0] == 0xfe && (a6->s6_addr[1] & 0xc0) == 0x80) return 1; /* link-local */
    /* documentation 2001:db8::/32 */
    if (a6->s6_addr[0] == 0x20 && a6->s6_addr[1] == 0x01 &&
        a6->s6_addr[2] == 0x0d && a6->s6_addr[3] == 0xb8) return 1;
    /* IPv4-compatible ::a.b.c.d (deprecated) */
    static const unsigned char v4compat[12] = {0,0,0,0,0,0,0,0,0,0,0,0};
    if (memcmp(a6->s6_addr, v4compat, 12) == 0) {
        unsigned int v4 = ((unsigned int)a6->s6_addr[12] << 24) |
                           ((unsigned int)a6->s6_addr[13] << 16) |
                           ((unsigned int)a6->s6_addr[14] << 8) |
                           ((unsigned int)a6->s6_addr[15]);
        if (v4 != 0) return ssrf_is_blocked_v4(v4);
    }
    return 0;
}

int ssrf_addr_blocked(const struct sockaddr *sa) {
    if (!sa) return 1;
    if (sa->sa_family == AF_INET) {
        unsigned int a = ntohl(((const struct sockaddr_in *)sa)->sin_addr.s_addr);
        return ssrf_is_blocked_v4(a);
    }
    if (sa->sa_family == AF_INET6) {
        const struct in6_addr *a6 = &((const struct sockaddr_in6 *)sa)->sin6_addr;
        return ssrf_is_blocked_v6(a6);
    }
    return 1;
}

int ssrf_host_allowed(const char *host, char *err, size_t errsz) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0) {
        snprintf(err, errsz, "dns resolution failed for %s", host);
        return -1;
    }
    int blocked = 0;
    for (struct addrinfo *p = res; p; p = p->ai_next) {
        if (ssrf_addr_blocked(p->ai_addr)) { blocked = 1; break; }
    }
    freeaddrinfo(res);
    if (blocked) { snprintf(err, errsz, "blocked private/loopback/link-local address for %s", host); return -1; }
    return 0;
}