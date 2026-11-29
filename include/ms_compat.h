#ifndef MSEARCH_COMPAT_H
#define MSEARCH_COMPAT_H

/*
 * Platform compatibility layer.
 * POSIX (Linux, Android/Termux/Bionic) uses native headers.
 * Windows (MinGW/MSYS or MSVC) maps sockets to Winsock2; MSVC-only shims for
 * C library functions MinGW already provides.
 */
#ifdef _WIN32

#include <winsock2.h>
#include <ws2tcpip.h>
#include <io.h>
#include <fcntl.h>
#include <direct.h>
#include <sys/stat.h>
#include <string.h>
#include <time.h>

typedef int socklen_t;

#ifndef mkdir
#define mkdir(p, m) _mkdir(p)
#endif

#if !defined(__MINGW32__)
/* MSVC lacks these POSIX names; MinGW provides them natively. */
#ifndef close
#define close _close
#endif
#ifndef read
#define read _read
#endif
#ifndef write
#define write _write
#endif
#ifndef strcasecmp
#define strcasecmp _stricmp
#endif
#ifndef strncasecmp
#define strncasecmp _strnicmp
#endif
#ifndef strdup
#define strdup _strdup
#endif
#ifndef strtok_r
#define strtok_r _strtok_r
#endif
#ifndef isatty
#define isatty _isatty
#endif
#ifndef CLOCK_MONOTONIC
#define CLOCK_MONOTONIC 1
#endif
static inline int clock_gettime(int clk_id, struct timespec *ts) {
    (void)clk_id;
    FILETIME ft;
    GetSystemTimeAsFileTime(&ft);
    unsigned long long t = ((unsigned long long)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
    ts->tv_sec = (time_t)(t / 10000000ULL - 11644473600ULL);
    ts->tv_nsec = (long)((t % 10000000ULL) * 100);
    return 0;
}
#endif /* !__MINGW32__ */

#else /* POSIX: Linux, Termux/Bionic */

#include <unistd.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <netdb.h>
#include <arpa/inet.h>

#endif

#endif