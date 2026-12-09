#define _GNU_SOURCE
#include "tui.h"
#include "agent.h"
#include "protocol.h"
#include "query.h"
#include "export.h"
#include "update.h"
#include "net.h"
#include "ollama.h"
#include "semantics.h"
#include "report.h"
#include "cache.h"
#include "queue.h"
#include "crawl.h"
#include "intensity.h"
#include "collections.h"
#include "tips.h"
#include "ms_compat.h"
#include "ms_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <signal.h>

#ifdef _WIN32
/* Full-screen TUI is POSIX-only; Windows uses the classic CLI. */
int tui_run(ms_db_t *db, search_provider_t *provider, volatile int *cancel) {
    (void)db; (void)provider; (void)cancel; return -1;
}
#else
#include <termios.h>
#include <poll.h>

static struct termios g_saved;
static int g_raw = 0;
static void restore(void) {
    if (g_raw) { tcsetattr(0, TCSAFLUSH, &g_saved); g_raw = 0; }
    fputs("\033[?25h\033[?1049l", stdout); fflush(stdout);
}
static void on_sig(int s) { (void)s; restore(); exit(0); }

static const char *pc_b(const char *s){ static char t[64]; snprintf(t,sizeof t,"\033[1m%s\033[0m",s); return t; }

static void jstr(const char *js, const char *k, char *o, size_t osz) {
    o[0]=0; char pat[64]; snprintf(pat,sizeof pat,"\"%s\"",k);
    const char *p=strstr(js,pat); if(!p)return; p=strchr(p+strlen(pat),':'); if(!p)return; p++;
    while(*p==' '||*p==':')p++; if(*p!='"')return; p++;
    size_t j=0; for(;*p&&j+1<osz;p++){ if(*p=='\\'&&p[1]){p++;o[j++]=*p;continue;} if(*p=='"')break; o[j++]=*p; } o[j]=0;
}
static long jnum(const char *js, const char *k) {
    char pat[64]; snprintf(pat,sizeof pat,"\"%s\"",k);
    const char *p=strstr(js,pat); if(!p)return 0; p=strchr(p+strlen(pat),':'); if(!p)return 0; p++;
    while(*p==' '||*p==':')p++; return strtol(p,NULL,10);
}

typedef struct { char *buf; size_t len, cap; } sbuf_t;
static void sb_add(sbuf_t *s, const char *line) {
    if (s->len + strlen(line) + 2 > s->cap) { size_t nc=s->cap?s->cap*2:4096; char *p=realloc(s->buf,nc); if(!p)return; s->buf=p; s->cap=nc; }
    s->len += (size_t)snprintf(s->buf+s->len, s->cap-s->len, "%s\n", line);
}
static void sb_addf(sbuf_t *s, const char *fmt, ...) {
    char l[1200]; va_list ap; va_start(ap,fmt); vsnprintf(l,sizeof l,fmt,ap); va_end(ap); sb_add(s,l);
}

static const char *MENU[] = {"Search","Add URL","Crawl","Stats","Graph","Export","Update","AI (Ollama)","Online/Offline","Quit"};
#define NMENU (int)(sizeof MENU/sizeof MENU[0])

static int g_offline = -1; /* -1 auto, 0 online, 1 offline */
static volatile int *g_cancel = 0;
static int g_queries = 0, g_sources = 0, g_help = 0;
static int is_offline(void) { return g_offline==1 || (g_offline==-1 && !net_online()); }

static void draw(sbuf_t *s, int sel, int focus, const char *input, int scroll, const char *coll) {
    fputs("\033[H\033[2J", stdout);
    printf("  \033[1;36m msearch \033[0m \xc2\xb7 %s \xc2\xb7 %s\n",
           coll ? coll : "default", is_offline() ? "Local Datasets" : "web scenarios");
    printf("  \xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\n");
    /* persistent search bar */
    printf("  %s\xe2\x9d\xaf%s %s\n", focus == 0 ? "\033[1;36m" : "\033[2m", focus == 0 ? "\033[0m" : "\033[0m", input);
    if (focus == 1 || input[0] == 0) {
        for (int i = 0; i < NMENU; i++)
            printf("  %s %s\n", i == sel ? "\033[1;36m\xe2\x9d\xaf\033[0m" : " ", i == sel ? pc_b(MENU[i]) : MENU[i]);
    } else {
        printf("  \033[2mType to search \xc2\xb7 ':' for commands \xc2\xb7 '?' help\033[0m\n");
    }
    printf("  \xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\n");
    char *copy = strdup(s->buf ? s->buf : "");
    if (copy) {
        char *save = NULL; char *lines[256]; int n = 0;
        for (char *ln = strtok_r(copy, "\n", &save); ln && n < 256; ln = strtok_r(NULL, "\n", &save)) lines[n++] = ln;
        int avail = 14, maxoff = n > avail ? n - avail : 0;
        if (scroll > maxoff) scroll = maxoff;
        if (scroll < 0) scroll = 0;
        for (int i = scroll; i < n && i < scroll + avail; i++) printf("%s\n", lines[i]);
        free(copy);
    }
    printf("  \xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\xe2\x94\x80\n");
    printf("  \033[2mTab focus \xc2\xb7 \xe2\x86\x91/\xe2\x86\x93 scroll \xc2\xb7 Enter run \xc2\xb7 ':' commands \xc2\xb7 q quit\033[0m\n");
    fflush(stdout);
}

static int tui_emit(void *ctx, const agent_event_t *ev) {
    sbuf_t *s = ctx; const char *t=ev->type, *pl=ev->payload_json;
    char v[512], u[1024], st[64];
    if (!strcmp(t,"query_planned")) { jstr(pl,"perspective",v,sizeof v); jstr(pl,"query",st,sizeof st); sb_addf(s,"🔍 %s: %s", v, st); }
    else if (!strcmp(t,"source_ranked")) { jstr(pl,"host",v,sizeof v); long sc=jnum(pl,"relevance"); sb_addf(s,"  source: %s (relevance %ld)", v, sc); }
    else if (!strcmp(t,"result_ranked")) { jstr(pl,"title",v,sizeof v); jstr(pl,"url",u,sizeof u); long sc=jnum(pl,"rank_score"); sb_addf(s,"  %s  (score %ld)", v[0]?v:u, sc); sb_addf(s,"     %s", u); }
    else if (!strcmp(t,"completed")) { long n=jnum(pl,"results"),sr=jnum(pl,"sources"); jstr(pl,"status",st,sizeof st); sb_addf(s,"Done: %ld results from %ld sources (%s)", n, sr, st); }
    else if (!strcmp(t,"error")) { jstr(pl,"message",v,sizeof v); if(!v[0]) jstr(pl,"errors",v,sizeof v); sb_addf(s,"Error: %s", v[0]?v:"search failed"); }
    return 0;
}

static void run_query(ms_db_t *db, search_provider_t *provider, const char *text, sbuf_t *s) {
    /* Clear previous results so the new query is not hidden. */
    s->len = 0; if (s->buf) s->buf[0] = 0;
    /* Cache: return stored results (24h TTL) when present. */
    const char *pname = is_offline() ? "native" : "web";
    char cached[4096];
    if (cache_get(db_handle(db), pname, text, cached, sizeof cached) && cached[0]) {
        sb_add(s, cached); return;
    }
    /* Offline → native FTS provider; online → the configured (web) provider. */
    search_provider_t *use = provider, *np = NULL;
    if (is_offline()) { np = search_provider_create("native", db); if (np) use = np; }
    agent_t *a = agent_create(db, use);
    if (!a) { if (np) np->close(np); return; }
    agent_set_cancel_flag(a, g_cancel);
    /* Semantic expansion: append dataset co-occurring terms to the query. */
    char expanded[4096]; snprintf(expanded, sizeof expanded, "%s", text);
    char sem[1024]; if (sem_expand(db_handle(db), text, "default", sem, sizeof sem) > 0 && sem[0]) {
        size_t el = strlen(expanded);
        if (el + 1 + strlen(sem) < sizeof expanded) { expanded[el++]=' '; memcpy(expanded+el, sem, strlen(sem)+1); }
    }
    char esc[4096]; size_t j=0;
    for (const char *p=expanded; *p && j+6<sizeof esc; p++){ if(*p=='"'||*p=='\\')esc[j++]='\\'; esc[j++]=*p; } esc[j]=0;
    /* Online → investigate (fetch+extract); offline → rank over local index. */
    const char *mode = is_offline() ? "rank" : "investigate";
    int ilevel = intensity_parse(getenv("MSEARCH_INTENSITY"));
    intensity_preset_t ip = intensity_preset(ilevel);
    char req[6144]; snprintf(req,sizeof req,"{\"protocol\":\"msearch/0.1\",\"type\":\"request\",\"request_id\":\"t1\",\"mode\":\"%s\",\"input\":{\"text\":\"%s\"},\"search\":{\"use_memory\":true},\"budget\":{\"queries\":%d,\"results_per_query\":%d,\"seconds\":30,\"bytes\":4000000},\"model\":{\"enabled\":false}}",mode,esc,ip.max_queries,ip.max_results);
    protocol_request_t pr; memset(&pr,0,sizeof pr);
    if (protocol_decode_request(req,strlen(req),&pr)!=0) return;
    int m=protocol_mode_from_str(pr.mode);
    agent_request_t ar; memset(&ar,0,sizeof ar);
    ar.request_id=pr.request_id; ar.mode=(m<0)?MS_MODE_RANK:(ms_mode_t)m;
    ar.input_text.ptr=pr.text; ar.input_text.len=strlen(pr.text);
    ar.max_queries=pr.max_queries; ar.max_results_per_query=pr.max_results_per_query;
    ar.max_seconds=pr.max_seconds; ar.max_bytes=pr.max_bytes; ar.use_memory=pr.use_memory;
    ar.source_count=ip.sources; ar.intensity=ilevel;
    ar.model_enabled=pr.model_enabled;
    agent_run(a,&ar,tui_emit,s);
    agent_destroy(a);
    if (np) np->close(np);
    /* Fallback: if the web scenarios returned nothing, try Local Datasets. */
    if (!is_offline() && s->len == 0) {
        search_provider_t *np2 = search_provider_create("native", db);
        if (np2) {
            agent_t *a2 = agent_create(db, np2);
            if (a2) {
                agent_set_cancel_flag(a2, g_cancel);
                agent_request_t ar2 = ar; ar2.mode = MS_MODE_RANK;
                agent_run(a2, &ar2, tui_emit, s);
                agent_destroy(a2);
            }
            np2->close(np2);
        }
    }
    protocol_free_request(&pr);
    g_queries++;
    g_sources = (int)s->len;
    if (s->buf && s->buf[0]) cache_put(pname, text, s->buf);
    else sb_add(s, "Local Datasets empty. Seed the corpus first:\n  Crawl: msearch crawl <url>\n  Add:   msearch add <url>\n  Then search works offline. For web discovery, set MSEARCH_SEARXNG_URL or MSEARCH_BRAVE_API_KEY.");
}

static void run_capture(int which, sqlite3 *h, sbuf_t *s) {
    char *buf=NULL; size_t sz=0;
    FILE *ms = open_memstream(&buf,&sz);
    if (!ms) return;
    if (which==0) cmd_stats(h,ms); else cmd_graph(h,ms);
    fclose(ms);
    sb_add(s, buf ? buf : "");
    free(buf);
}

static void run_palette(ms_db_t *db, search_provider_t *provider, const char *line, sbuf_t *s) {
    char buf[1024]; snprintf(buf, sizeof buf, "%s", line);
    char *sp = NULL; char *cmd = strtok_r(buf, " ", &sp);
    if (!cmd) return;
    char *arg = strtok_r(NULL, "", &sp);
    while (arg && *arg == ' ') arg++;
    char msg[1200];
    if (!strcmp(cmd, "add") && arg) { char *av[] = {"msearch","add",arg,NULL}; msearch_run(av, msg, sizeof msg); sb_add(s, msg); }
    else if (!strcmp(cmd, "crawl") && arg) { crawl_site(arg, 4, 500, "default", 0, 0, g_cancel); sb_addf(s, "crawled %s", arg); }
    else if (!strcmp(cmd, "stats")) run_capture(0, db_handle(db), s);
    else if (!strcmp(cmd, "graph")) run_capture(1, db_handle(db), s);
    else if (!strcmp(cmd, "export") && arg) { int rc = export_md(db_handle(db), arg); sb_addf(s, rc==0?"exported %s":"export failed", arg); }
    else if (!strcmp(cmd, "learn")) { char *b=NULL; size_t z=0; FILE *ms=open_memstream(&b,&z); if(ms){ tips_lesson(arg, ms); fclose(ms); sb_add(s, b?b:""); free(b);} }
    else if (!strcmp(cmd, "collections")) { char *b=NULL; size_t z=0; FILE *ms=open_memstream(&b,&z); if(ms){ collections_list(db_handle(db), ms); fclose(ms); sb_add(s, b?b:""); free(b);} }
    else if (!strcmp(cmd, "help")) sb_add(s, "commands: add <url> \xc2\xb7 crawl <url> \xc2\xb7 stats \xc2\xb7 graph \xc2\xb7 export <file> \xc2\xb7 learn [topic] \xc2\xb7 collections \xc2\xb7 quit");
    else sb_addf(s, "unknown command: %s", cmd);
    (void)provider;
}

/* Read one byte, waiting at most ms. Returns 1 on a byte, 0 on timeout/EOF. */
static int read_byte_timeout(char *out, int ms) {
    struct pollfd pfd; pfd.fd = 0; pfd.events = POLLIN; pfd.revents = 0;
    if (poll(&pfd, 1, ms) <= 0) return 0;
    return read(0, out, 1) == 1;
}

/* Activate the selected menu item. Returns 1 to quit, 2 to switch focus to
   the search bar, 0 to stay in menu focus. */
static int menu_activate(ms_db_t *db, search_provider_t *provider, int sel,
                         const char *input, sbuf_t *s) {
    char line[4400];
    switch (sel) {
    case 0: /* Search */
        return 2;
    case 1: /* Add URL */
        if (input && input[0]) { snprintf(line, sizeof line, "add %s", input); run_palette(db, provider, line, s); }
        else sb_add(s, "Add URL: type a URL in the search bar, Tab to this menu, then Enter.");
        return 0;
    case 2: /* Crawl */
        if (input && input[0]) { snprintf(line, sizeof line, "crawl %s", input); run_palette(db, provider, line, s); }
        else sb_add(s, "Crawl: type a URL in the search bar, Tab to this menu, then Enter.");
        return 0;
    case 3: /* Stats */
        run_capture(0, db_handle(db), s); return 0;
    case 4: /* Graph */
        run_capture(1, db_handle(db), s); return 0;
    case 5: /* Export */
        if (input && input[0]) { int rc = export_md(db_handle(db), input); sb_addf(s, rc==0?"exported %s":"export failed", input); }
        else sb_add(s, "Export: type an output filename in the search bar, Tab to this menu, then Enter.");
        return 0;
    case 6: { /* Update */
        const char *src = getenv("MSEARCH_SRC");
        char homedir[1024];
        if (!src || !src[0]) {
            const char *home = getenv("HOME");
            snprintf(homedir, sizeof homedir, "%s/msearch", home ? home : ".");
            src = homedir;
        }
        char out[1024]; out[0] = 0;
        int urc = msearch_update(src, out, sizeof out);
        sb_addf(s, "update: %s (rc %d)", out, urc);
        return 0;
    }
    case 7: /* AI (Ollama) */
        sb_addf(s, "AI (Ollama): %s. Model-backed answers are enabled from the CLI — see 'msearch help'.",
                ollama_available() ? "installed" : "not installed (pkg install ollama)");
        return 0;
    case 8: /* Online/Offline */
        g_offline = is_offline() ? 0 : 1;
        sb_addf(s, "mode: %s", is_offline() ? "Local Datasets" : "web scenarios");
        return 0;
    case 9: /* Quit */
        return 1;
    }
    return 0;
}

int tui_run(ms_db_t *db, search_provider_t *provider, volatile int *cancel) {
    if (!isatty(0) || !isatty(1)) return -1;
    if (tcgetattr(0,&g_saved)!=0) return -1;
    struct termios raw=g_saved; raw.c_lflag&=~(ICANON|ECHO); raw.c_cc[VMIN]=1; raw.c_cc[VTIME]=0;
    tcsetattr(0,TCSAFLUSH,&raw); g_raw=1; signal(SIGINT,on_sig);
    fputs("\033[?1049h\033[?25l", stdout);

    g_cancel = cancel;
    sqlite3 *h = db_handle(db);

    sbuf_t results = {0};
    int sel = 0, focus = 0, scroll = 0;
    char input[4096]; size_t ilen = 0; input[0] = 0;
    char coll[256]; collection_current(h, coll, sizeof coll);

    char fr[64];
    if (meta_get(h, "first_run", fr, sizeof fr) != 0) {
        sb_add(&results, "Welcome to Meta Seer \xe2\x80\x94 type a question and press Enter.");
        sb_add(&results, "  ':' commands \xc2\xb7 Tab focus \xc2\xb7 ? help \xc2\xb7 q quit");
        meta_set(h, "first_run", "1");
    }
    draw(&results, sel, focus, input, scroll, coll);

    for (;;) {
        char ch;
        if (read(0,&ch,1) <= 0) break;
        if (ch == 3) break;
        if (ch == 4 && ilen == 0) break;
        if (ch=='\n'||ch=='\r') {
            input[ilen]=0;
            if (focus==1) {
                int act = menu_activate(db, provider, sel, input, &results);
                if (act==1) break;
                if (act==2) focus=0;
                ilen=0; input[0]=0; scroll=0; draw(&results,sel,focus,input,scroll,coll); continue;
            }
            if (input[0]==':' && ilen>1) run_palette(db, provider, input+1, &results);
            else if (input[0]) {
                sb_add(&results, "Searching..."); scroll=0;
                draw(&results,sel,focus,input,scroll,coll);
                run_query(db, provider, input, &results);
            }
            ilen=0; input[0]=0; scroll=0; draw(&results,sel,focus,input,scroll,coll); continue;
        }
        if (ch==127||ch==8) { if(ilen>0)input[--ilen]=0; draw(&results,sel,focus,input,scroll,coll); continue; }
        if (ch=='\t') { focus = focus?0:1; draw(&results,sel,focus,input,scroll,coll); continue; }
        if (ch=='?') {
            if (!g_help) sb_add(&results,
                "Help: type a question, Enter to search. ':' commands (add/crawl/stats/graph/export/learn/collections). "
                "Tab focuses the menu, arrows select, Enter activates. 'q' quits when the search bar is empty.");
            g_help = !g_help; draw(&results,sel,focus,input,scroll,coll); continue;
        }
        if (ch=='q' && ilen==0) break;
        if (ch==27) {
            /* Arrow keys arrive as ESC [ A/B (or ESC O A/B); a lone Esc must
               not block waiting for bytes that will never come. */
            char b1,b2;
            if (!read_byte_timeout(&b1, 50)) continue;
            if (!read_byte_timeout(&b2, 50)) continue;
            if ((b1=='['||b1=='O')&&b2=='A'){ if(focus==1) sel=(sel+NMENU-1)%NMENU; else scroll--; draw(&results,sel,focus,input,scroll,coll); }
            else if ((b1=='['||b1=='O')&&b2=='B'){ if(focus==1) sel=(sel+1)%NMENU; else scroll++; draw(&results,sel,focus,input,scroll,coll); }
            continue;
        }
        if (ch>=32 && ilen+1<sizeof input){ input[ilen++]=ch; input[ilen]=0; scroll=0; draw(&results,sel,focus,input,scroll,coll); }
    }
    report_write("session", g_queries, g_sources, g_offline?"local-datasets":"digital-world", "");
    free(results.buf);
    restore();
    return 0;
}
#endif