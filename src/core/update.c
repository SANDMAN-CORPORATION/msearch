#include "update.h"
#include "ms_compat.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static long long now_ms(void) {
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) == 0)
        return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
    return 0;
}

#ifdef _WIN32
int msearch_run(char *const argv[], char *out, size_t outsz) {
    (void)argv; (void)out; (void)outsz;
    return -1;
}
int msearch_update(const char *src, char *out, size_t outsz) {
    (void)src;
    printf("[msearch:update] source: %s\n", src ? src : "(null)");
    printf("[msearch:update] Windows: automatic pull+build is not supported.\n");
    printf("[msearch:update]        run manually:  git pull --ff-only origin main && make\n");
    snprintf(out, outsz, "use: git pull && make (Windows)");
    return 1;
}
#else
#include <sys/wait.h>
#include <unistd.h>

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
    /* Drain the pipe fully (a child writing more than the pipe buffer would
       otherwise block); store only what fits, and tolerate out==NULL. */
    while ((r = read(fds[0], buf, sizeof buf)) > 0) {
        if (out && outsz > 0 && n + (size_t)r < outsz) {
            memcpy(out + n, buf, (size_t)r); n += (size_t)r;
        }
    }
    if (out && outsz > 0) out[n] = 0;
    close(fds[0]);
    int st = 0;
    waitpid(pid, &st, 0);
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

/* Print a titled section, indenting any captured command output for readability. */
static void print_section(const char *title, const char *output, long long elapsed_ms) {
    printf("[msearch:update] %s (%lld ms)\n", title, elapsed_ms);
    if (output && output[0]) {
        const char *p = output;
        while (*p) {
            const char *nl = strchr(p, '\n');
            if (nl) {
                size_t len = (size_t)(nl - p);
                printf("    %.*s\n", (int)len, p);
                p = nl + 1;
            } else {
                printf("    %s\n", p);
                break;
            }
        }
    } else {
        printf("    (no output)\n");
    }
}

static int run_step(char *const argv[], char *out, size_t outsz,
                    long long *elapsed_out) {
    long long t0 = now_ms();
    int rc = msearch_run(argv, out, outsz);
    long long t1 = now_ms();
    if (elapsed_out) *elapsed_out = t1 - t0;
    return rc;
}

int msearch_update(const char *src, char *out, size_t outsz) {
    if (!src || !src[0]) {
        const char *msg = "no source dir (set MSEARCH_SRC)";
        printf("[msearch:update] %s\n", msg);
        snprintf(out, outsz, "%s", msg);
        return 1;
    }
    out[0] = 0;
    long long t_start = now_ms();

    printf("[msearch:update] ========================================\n");
    printf("[msearch:update]  msearch updater — pull + rebuild\n");
    printf("[msearch:update]  source: %s\n", src);
    printf("[msearch:update] ========================================\n");

    /* ---- Step 0: working-tree status (what's broken / modified) ---- */
    printf("[msearch:update] step 0/3: checking working tree ...\n");
    long long e0 = 0;
    char status_out[2048] = {0};
    char *stargv[] = { "git", "-C", (char *)src, "status", "--short", NULL };
    int rc = run_step(stargv, status_out, sizeof status_out, &e0);
    if (rc != 0 && rc != 1) {
        /* rc==1 can mean "nothing to commit" or not a repo; treat non-fatal. */
        print_section("git status", status_out, e0);
    } else {
        print_section("git status", status_out, e0);
    }
    if (status_out[0]) {
        printf("[msearch:update]   working tree has uncommitted changes (see above).\n");
    }

    /* ---- Step 1: git pull --ff-only origin main ---- */
    printf("[msearch:update] step 1/3: pulling latest from origin/main ...\n");
    long long e1 = 0;
    char pull_out[2048] = {0};
    char *pull[] = { "git", "-C", (char *)src, "pull", "--ff-only", "origin", "main", NULL };
    rc = run_step(pull, pull_out, sizeof pull_out, &e1);
    print_section("git pull", pull_out, e1);
    if (rc != 0) {
        const char *msg = "git pull failed (offline, no git, or local changes block fast-forward).";
        printf("[msearch:update] %s\n", msg);
        snprintf(out, outsz, "%s", msg);
        return rc;
    }
    printf("[msearch:update]   pull: up to date or fast-forwarded.\n");

    /* ---- Step 2: make ---- */
    printf("[msearch:update] step 2/3: building with make ...\n");
    long long e2 = 0;
    char build_out[8192] = {0};
    char *mk[] = { "make", "-C", (char *)src, NULL };
    rc = run_step(mk, build_out, sizeof build_out, &e2);
    print_section("make", build_out, e2);
    if (rc != 0) {
        const char *msg = "build failed.";
        printf("[msearch:update] %s\n", msg);
        snprintf(out, outsz, "%s", msg);
        return rc;
    }
    printf("[msearch:update]   build: succeeded.\n");

    /* ---- Step 3: verify binary exists ---- */
    printf("[msearch:update] step 3/3: verifying binary ...\n");
    long long e3 = 0;
    char binpath[4096];
    snprintf(binpath, sizeof binpath, "%s/msearch", src);
    /* build the test command inline */
    char testcmd[4200];
    snprintf(testcmd, sizeof testcmd, "test -x '%s/msearch'", src);
    char *shcmd[] = { "sh", "-c", testcmd, NULL };
    rc = run_step(shcmd, NULL, 0, &e3);
    if (rc != 0) {
        const char *msg = "build did not produce a runnable msearch binary.";
        printf("[msearch:update] %s\n", msg);
        snprintf(out, outsz, "%s", msg);
        return 1;
    }
    printf("[msearch:update]   binary: %s\n", binpath);

    /* ---- Done ---- */
    long long t_end = now_ms();
    const char *done = "updated and rebuilt";
    printf("[msearch:update] ========================================\n");
    printf("[msearch:update]  %s: %s\n", done, src);
    printf("[msearch:update]  total time: %lld ms\n", t_end - t_start);
    printf("[msearch:update] ========================================\n");
    snprintf(out, outsz, "%s: %s (%lld ms)", done, src, t_end - t_start);
    return 0;
}
#endif
