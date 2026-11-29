#include "update.h"
#include "ms_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <stdlib.h>
int msearch_run(char *const argv[], char *out, size_t outsz) {
    (void)argv; snprintf(out, outsz, "not supported on Windows"); return -1;
}
int msearch_update(const char *src, char *out, size_t outsz) {
    (void)src; snprintf(out, outsz, "use: git pull && make (Windows)"); return 1;
}
#else
#include <sys/wait.h>

/* Run argv, capture combined output into out. Returns exit code, or -1 on spawn fail. */
int msearch_run(char *const argv[], char *out, size_t outsz) {
    int fds[2];
    if (pipe(fds) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(fds[0]); close(fds[1]); return -1; }
    if (pid == 0) {
        dup2(fds[1], 1); dup2(fds[1], 2);
        close(fds[0]); close(fds[1]);
        execvp(argv[0], argv);
        _exit(127);
    }
    close(fds[1]);
    size_t n = 0;
    char buf[512];
    ssize_t r;
    while ((r = read(fds[0], buf, sizeof buf)) > 0 && n + (size_t)r < outsz) {
        memcpy(out + n, buf, (size_t)r); n += (size_t)r;
    }
    out[n] = 0;
    close(fds[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

int msearch_update(const char *src, char *out, size_t outsz) {
    if (!src || !src[0]) { snprintf(out, outsz, "no source dir (set MSEARCH_SRC)"); return 1; }
    char *pull[] = { "git", "-C", (char *)src, "pull", "--ff-only", "origin", "main", NULL };
    int rc = msearch_run(pull, out, outsz);
    if (rc != 0) { snprintf(out, outsz, "git pull failed (offline or no git)."); return rc; }
    char *mk[] = { "make", "-C", (char *)src, NULL };
    rc = msearch_run(mk, out, outsz);
    if (rc != 0) { snprintf(out, outsz, "build failed. %s", out); return rc; }
    snprintf(out, outsz, "updated and rebuilt: %s", src);
    return 0;
}
#endif