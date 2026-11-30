#include "net.h"
#include "ms_compat.h"
#include <string.h>
#include <time.h>

#ifdef _WIN32
int net_online(void) { return 1; }
void net_reset(void) {}
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>

static int g_cache = -1;
static time_t g_ts = 0;

static int probe(void) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return 0;
    struct sockaddr_in a; memset(&a, 0, sizeof a);
    a.sin_family = AF_INET; a.sin_port = htons(443);
    inet_pton(AF_INET, "1.1.1.1", &a.sin_addr);
    int fl = fcntl(fd, F_GETFL, 0); fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    int rc = connect(fd, (struct sockaddr *)&a, sizeof a);
    int ok = 0;
    if (rc == 0) ok = 1;
    else {
        fd_set w; FD_ZERO(&w); FD_SET(fd, &w);
        struct timeval tv = {1, 0};
        if (select(fd + 1, NULL, &w, NULL, &tv) > 0) {
            int err = 0; socklen_t l = sizeof err;
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &l);
            ok = (err == 0);
        }
    }
    close(fd);
    return ok;
}

int net_online(void) {
    time_t now = time(NULL);
    if (g_cache >= 0 && now - g_ts < 5) return g_cache;
    g_cache = probe();
    g_ts = now;
    return g_cache;
}

void net_reset(void) { g_cache = -1; g_ts = 0; }
#endif