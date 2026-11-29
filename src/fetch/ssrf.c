#include "fetch.h"
#include <stdio.h>
#include <string.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>

static int is_blocked_v4(unsigned int a) {
    unsigned int b1 = (a >> 24) & 0xff, b2 = (a >> 16) & 0xff;
    if (a == 0x7f000001u) return 1;                 /* loopback */
    if (b1 == 10) return 1;                          /* RFC1918 */
    if (b1 == 172 && b2 >= 16 && b2 <= 31) return 1; /* RFC1918 */
    if (b1 == 192 && b2 == 168) return 1;            /* RFC1918 */
    if (b1 == 169 && b2 == 254) return 1;            /* link-local */
    if (b1 == 0) return 1;                           /* this host */
    return 0;
}

static int is_blocked_v6(const struct in6_addr *a6) {
    static const unsigned char lo[16] = {0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1};
    static const unsigned char ll[16] = {0xfe,0x80,0,0,0,0,0,0,0,0,0,0,0,0,0,0};
    if (memcmp(&a6->s6_addr, lo, 16) == 0) return 1; /* loopback */
    if (memcmp(&a6->s6_addr, ll, 2) == 0) return 1;  /* link-local fe80::/10 */
    if ((a6->s6_addr[0] & 0xfe) == 0xfc) return 1;   /* ULA fc00::/7 */
    return 0;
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
        if (p->ai_family == AF_INET) {
            unsigned int a = ntohl(((struct sockaddr_in *)p->ai_addr)->sin_addr.s_addr);
            if (is_blocked_v4(a)) { blocked = 1; break; }
        } else if (p->ai_family == AF_INET6) {
            struct in6_addr *a6 = &((struct sockaddr_in6 *)p->ai_addr)->sin6_addr;
            if (is_blocked_v6(a6)) { blocked = 1; break; }
        }
    }
    freeaddrinfo(res);
    if (blocked) { snprintf(err, errsz, "blocked private/loopback/link-local address for %s", host); return -1; }
    return 0;
}