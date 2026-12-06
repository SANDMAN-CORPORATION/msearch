#define _GNU_SOURCE
#include "http.h"
#include <stdio.h>
#include <string.h>
#ifndef _WIN32
#include <sys/socket.h>
#include <unistd.h>
#endif

static int fails = 0;
#define CK(c, m) do { if (!(c)) { printf("FAIL: %s\n", m); fails++; } } while (0)

int main(void) {
    const char *js = "{\"url\":\"http://x/a?b=1\",\"depth\":3,\"nested\":{\"url\":\"nope\"}}";
    char v[256];
    CK(jget(js, strlen(js), "url", v, sizeof v) == 1 && strcmp(v, "http://x/a?b=1") == 0, "top-level url");
    CK(jget(js, strlen(js), "depth", v, sizeof v) == 1 && strcmp(v, "3") == 0, "top-level depth");
    CK(jget(js, strlen(js), "missing", v, sizeof v) == 0, "missing field");

#ifndef _WIN32
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) { printf("socketpair fail\n"); return 1; }
    const char *req = "POST /crawl HTTP/1.1\r\nContent-Length: 2\r\n\r\nhi";
    (void)!write(sv[1], req, strlen(req));
    char buf[8192], method[8] = {0}, path[256] = {0}, query[512] = {0};
    char *body = NULL; size_t blen = 0;
    int rc = read_request(sv[0], buf, sizeof buf, method, sizeof method,
                          path, sizeof path, query, sizeof query, &body, &blen);
    CK(rc == 0, "read_request ok");
    CK(strcmp(method, "POST") == 0, "method parsed");
    CK(strcmp(path, "/crawl") == 0, "path parsed");
    CK(blen == 2 && body && memcmp(body, "hi", 2) == 0, "body framed");
    close(sv[0]); close(sv[1]);
#endif

    if (fails) { printf("%d failures\n", fails); return 1; }
    printf("test_http: ok\n");
    return 0;
}