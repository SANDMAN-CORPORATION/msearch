#define _GNU_SOURCE
#include "tui.h"
#include "agent.h"
#include "protocol.h"
#include "ms_compat.h"
#include "ms_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>

#ifdef _WIN32
/* Full-screen TUI is POSIX-only; Windows uses the classic CLI. */
int tui_run(ms_db_t *db, search_provider_t *provider, volatile int *cancel) {
    (void)db; (void)provider; (void)cancel; return -1;
}
#else
#include <termios.h>

static const char *pc_line(const char *a, const char *b, const char *c);

static struct termios g_saved;
static int g_raw = 0;

static void restore(void) {
    if (g_raw) { tcsetattr(0, TCSAFLUSH, &g_saved); g_raw = 0; }
    fputs("\033[?25h\033[?1049l", stdout);
    fflush(stdout);
}

static void on_sig(int s) { (void)s; restore(); exit(0); }

/* tiny JSON string/num extractors (flat object) */
static void jstr(const char *js, const char *k, char *o, size_t osz) {
    o[0] = 0; char pat[64]; snprintf(pat, sizeof pat, "\"%s\"", k);
    const char *p = strstr(js, pat); if (!p) return;
    p = strchr(p + strlen(pat), ':'); if (!p) return; p++;
    while (*p==' '||*p==':') p++; if (*p!='"') return; p++;
    size_t j=0; for (; *p && j+1<osz; p++){ if(*p=='\\'&&p[1]){p++;o[j++]=*p;continue;} if(*p=='"')break; o[j++]=*p; } o[j]=0;
}
static long jnum(const char *js, const char *k) {
    char pat[64]; snprintf(pat, sizeof pat, "\"%s\"", k);
    const char *p = strstr(js, pat); if (!p) return 0;
    p = strchr(p + strlen(pat), ':'); if (!p) return 0; p++;
    while (*p==' '||*p==':') p++; return strtol(p, NULL, 10);
}

typedef struct { char *buf; size_t len, cap; } sbuf_t;
static void sb_add(sbuf_t *s, const char *line) {
    if (s->len + strlen(line) + 2 > s->cap) {
        size_t nc = s->cap ? s->cap * 2 : 4096;
        char *p = realloc(s->buf, nc); if (!p) return; s->buf = p; s->cap = nc;
    }
    s->len += (size_t)snprintf(s->buf + s->len, s->cap - s->len, "%s\n", line);
}

static int tui_emit(void *ctx, const agent_event_t *ev) {
    sbuf_t *s = ctx;
    const char *t = ev->type, *pl = ev->payload_json;
    char v[512], u[1024], st[64];
    if (!strcmp(t, "query_planned")) { jstr(pl,"perspective",v,sizeof v); jstr(pl,"query",st,sizeof st); sb_add(s, pc_line("🔍 ", v, st)); }
    else if (!strcmp(t, "result_ranked")) { jstr(pl,"title",v,sizeof v); jstr(pl,"url",u,sizeof u); long sc=jnum(pl,"rank_score"); char l[1200]; snprintf(l,sizeof l,"  %s  (score %ld)", v[0]?v:u, sc); sb_add(s,l); char l2[1100]; snprintf(l2,sizeof l2,"     %s",u); sb_add(s,l2); }
    else if (!strcmp(t, "completed")) { long n=jnum(pl,"results"),sr=jnum(pl,"sources"); jstr(pl,"status",st,sizeof st); char l[256]; snprintf(l,sizeof l,"Done: %ld results from %ld sources (%s)",n,sr,st); sb_add(s,l); }
    else if (!strcmp(t, "error")) { jstr(pl,"message",v,sizeof v); char l[600]; snprintf(l,sizeof l,"Error: %s",v[0]?v:"search failed"); sb_add(s,l); }
    return 0;
}

/* helper to build "prefix + title + suffix" */
static const char *pc_line(const char *a, const char *b, const char *c) {
    static char tmp[1200]; snprintf(tmp, sizeof tmp, "%s%s: %s", a, b, c); return tmp;
}

static void draw(sbuf_t *s, const char *input) {
    fputs("\033[H\033[2J", stdout);
    printf("  msearch  ·  local-first web research  ·  (q to quit)\n");
    printf("  ─────────────────────────────────────────────\n");
    /* show last ~20 result lines */
    char *copy = strdup(s->buf ? s->buf : "");
    if (copy) {
        char *save = NULL;
        char *lines[64]; int n = 0;
        for (char *ln = strtok_r(copy, "\n", &save); ln && n < 64; ln = strtok_r(NULL, "\n", &save)) lines[n++] = ln;
        int start = n > 18 ? n - 18 : 0;
        for (int i = start; i < n; i++) printf("%s\n", lines[i]);
        free(copy);
    }
    printf("  ─────────────────────────────────────────────\n> %s", input);
    fflush(stdout);
}

int tui_run(ms_db_t *db, search_provider_t *provider, volatile int *cancel) {
    if (!isatty(0) || !isatty(1)) return -1;
    if (tcgetattr(0, &g_saved) != 0) return -1;
    struct termios raw = g_saved;
    raw.c_lflag &= ~(ICANON | ECHO);
    raw.c_cc[VMIN] = 1; raw.c_cc[VTIME] = 0;
    tcsetattr(0, TCSAFLUSH, &raw); g_raw = 1;
    signal(SIGINT, on_sig);
    fputs("\033[?1049h\033[?25l", stdout);

    agent_t *a = agent_create(db, provider);
    if (!a) { restore(); return -1; }
    agent_set_cancel_flag(a, cancel);

    sbuf_t results = {0};
    char input[4096]; size_t ilen = 0;
    draw(&results, input);
    for (;;) {
        char ch;
        if (read(0, &ch, 1) <= 0) break;
        if (ch == 3) break;                 /* Ctrl-C */
        if (ch == 4 && ilen == 0) break;    /* Ctrl-D */
        if (ch == '\n' || ch == '\r') {
            input[ilen] = 0;
            if (ilen > 0) {
                char rid[16]; snprintf(rid, sizeof rid, "t%lu", (unsigned long)results.len);
                char esc[4096]; /* minimal escape */
                size_t j=0; for (const char *p=input; *p && j+6<sizeof esc; p++){ if(*p=='"'||*p=='\\')esc[j++]='\\'; esc[j++]=*p; } esc[j]=0;
                char req[6144]; snprintf(req,sizeof req,"{\"protocol\":\"msearch/0.1\",\"type\":\"request\",\"request_id\":\"%s\",\"mode\":\"rank\",\"input\":{\"text\":\"%s\"},\"search\":{\"use_memory\":true},\"budget\":{\"queries\":4,\"results_per_query\":10,\"seconds\":30,\"bytes\":4000000},\"model\":{\"enabled\":false}}",rid,esc);
                protocol_request_t pr; memset(&pr,0,sizeof pr);
                if (protocol_decode_request(req,strlen(req),&pr)==0) {
                    int m=protocol_mode_from_str(pr.mode);
                    agent_request_t ar; memset(&ar,0,sizeof ar);
                    ar.request_id=pr.request_id; ar.mode=(m<0)?MS_MODE_RANK:(ms_mode_t)m;
                    ar.input_text.ptr=pr.text; ar.input_text.len=strlen(pr.text);
                    ar.max_queries=pr.max_queries; ar.max_results_per_query=pr.max_results_per_query;
                    ar.max_seconds=pr.max_seconds; ar.max_bytes=pr.max_bytes; ar.use_memory=pr.use_memory;
                    ar.model_enabled=pr.model_enabled;
                    agent_run(a,&ar,tui_emit,&results);
                    protocol_free_request(&pr);
                }
                ilen = 0; input[0] = 0;
            }
            draw(&results, input);
            continue;
        }
        if (ch == 127 || ch == 8) { if (ilen > 0) input[--ilen] = 0; draw(&results, input); continue; }
        if (ch >= 32 && ilen + 1 < sizeof input) { input[ilen++] = ch; input[ilen] = 0; draw(&results, input); }
    }
    agent_destroy(a);
    free(results.buf);
    restore();
    return 0;
}
#endif
