#define _GNU_SOURCE
#include "crawl.h"
#include "fetch.h"
#include "extract.h"
#include "db.h"
#include "collections.h"
#include "dedup.h"
#include "url.h"
#include "ms_compat.h"
#include <curl/curl.h>
#include <sqlite3.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifndef _WIN32
#include <pthread.h>
#include <unistd.h>
#endif

#ifdef _WIN32
typedef int ms_mutex_t;
#define ms_mutex_init(m, a) (*(m) = 0)
#define ms_mutex_lock(m) ((void)0)
#define ms_mutex_unlock(m) ((void)0)
#define ms_mutex_destroy(m) ((void)0)
#else
typedef pthread_mutex_t ms_mutex_t;
#define ms_mutex_init(m, a) pthread_mutex_init((m), (a))
#define ms_mutex_lock(m) pthread_mutex_lock((m))
#define ms_mutex_unlock(m) pthread_mutex_unlock((m))
#define ms_mutex_destroy(m) pthread_mutex_destroy((m))
#endif

/* ---------- small helpers ---------- */

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void ms_sleep(long ms) {
    if (ms <= 0) return;
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (ms % 1000) * 1000000L;
    nanosleep(&ts, NULL);
}

typedef struct { char host[256]; char scheme[16]; char path[1024]; } urlparts_t;

static void parse_url(const char *url, urlparts_t *p) {
    p->host[0] = 0; p->scheme[0] = 0; p->path[0] = '/';
    CURLU *u = curl_url();
    if (u && curl_url_set(u, CURLUPART_URL, url, 0) == CURLUE_OK) {
        char *hh = NULL, *ss = NULL, *pp = NULL;
        if (curl_url_get(u, CURLUPART_HOST, &hh, 0) == CURLUE_OK && hh) { snprintf(p->host, sizeof p->host, "%s", hh); curl_free(hh); }
        if (curl_url_get(u, CURLUPART_SCHEME, &ss, 0) == CURLUE_OK && ss) { snprintf(p->scheme, sizeof p->scheme, "%s", ss); curl_free(ss); }
        if (curl_url_get(u, CURLUPART_PATH, &pp, 0) == CURLUE_OK && pp) { snprintf(p->path, sizeof p->path, "%s", pp[0] ? pp : "/"); curl_free(pp); }
        curl_url_cleanup(u);
    }
    for (char *x = p->host; *x; x++) *x = (char)tolower((unsigned char)*x);
}

static void first_seg(const char *path, char *out, size_t osz) {
    out[0] = '/';
    if (path[0] == '/' && path[1]) {
        const char *s = path + 1;
        const char *sl = strchr(s, '/');
        size_t l = sl ? (size_t)(sl - s) : strlen(s);
        if (l > 0 && l < osz) { memcpy(out, s, l); out[l] = 0; }
    }
}

/* Minimal public-suffix fallback (used when libpsl is unavailable). */
static const char *MULTI_SUFFIX[] = {
    "co.uk","org.uk","ac.uk","gov.uk","com.au","net.au","org.au","co.jp","co.nz",
    "co.za","com.br","com.cn","com.mx","co.in","co.kr","com.sg","com.hk", NULL
};

static void registrable_domain(const char *host, char *out, size_t osz) {
#ifdef HAVE_LIBPSL
    const char *d = psl_registrable_domain(host);
    snprintf(out, osz, "%s", (d && d[0]) ? d : host);
#else
    const char *dot1 = strrchr(host, '.');
    if (!dot1) { snprintf(out, osz, "%s", host); return; }
    const char *dot2 = dot1 > host ? strrchr(host, '.') : NULL;
    /* find start of the label before the last dot */
    const char *label_start = dot1;
    while (label_start > host && label_start[-1] != '.') label_start--;
    if (dot2 && label_start > host) {
        /* candidate two-label suffix = label_start..end */
        for (int i = 0; MULTI_SUFFIX[i]; i++) {
            size_t sl = strlen(MULTI_SUFFIX[i]);
            if (strlen(label_start) == sl && strcasecmp(label_start, MULTI_SUFFIX[i]) == 0) {
                /* need three labels: find the dot before label_start */
                const char *dot3 = NULL;
                for (const char *q = label_start - 1; q >= host; q--) {
                    if (*q == '.') { dot3 = q; break; }
                }
                if (dot3) label_start = dot3 + 1;
                break;
            }
        }
    }
    snprintf(out, osz, "%s", label_start);
#endif
}

/* ---------- shared crawl state ---------- */

typedef struct {
    ms_db_t *db;
    crawl_cfg_t cfg;
    char host0[256];
    char domain0[256];
    char scheme0[8];
    int added, skipped, total, in_flight, active_hosts;
    long long start_ms;
    long long last_progress_ms;
    long long run_id;
    int max_pages_hit;
    ms_mutex_t dbmu;
    volatile int *cancel;
    crawl_progress_fn2 progress;
    void *pctx;
} crawl_shared_t;

static void emit_progress(crawl_shared_t *s, const char *cur) {
    if (!s->progress) return;
    long long now = now_ms();
    if (now - s->last_progress_ms < 200) return;
    s->last_progress_ms = now;
    crawl_progress_t p;
    memset(&p, 0, sizeof p);
    p.added = s->added; p.skipped = s->skipped; p.total = s->total;
    p.in_flight = s->in_flight; p.active_hosts = s->active_hosts;
    double secs = (now - s->start_ms) / 1000.0;
    p.pages_per_sec = secs > 0.1 ? s->total / secs : 0.0;
    p.current_url = cur;
    s->progress(&p, s->pctx);
}

static int in_scope(crawl_shared_t *s, const char *host) {
    if (s->cfg.allow_external) return 1;
    if (s->cfg.scope && strcmp(s->cfg.scope, "domain") == 0) {
        char a[256], b[256];
        registrable_domain(host, a, sizeof a);
        registrable_domain(s->domain0, b, sizeof b);
        return strcasecmp(a, b) == 0;
    }
    return strcasecmp(host, s->host0) == 0;
}

/* ---------- robots ---------- */

static int robots_check(crawl_shared_t *s, const char *host, const char *scheme,
                        const char *path) {
    char body[8192]; long long ts = 0;
    int r = robots_cache_get(s->db, host, body, sizeof body, &ts);
    if (r == 0) {
        char rb[2048];
        snprintf(rb, sizeof rb, "%s://%s/robots.txt", scheme, host);
        fetch_result_t rr; char e[128] = {0};
        int f = fetch_url(rb, &rr, 5000, 262144, s->cancel, e, sizeof e);
        if (f == 0) {
            const char *b = rr.body ? (const char *)rr.body : "";
            if (rr.status_code == 404 || rr.status_code == 0 || b[0] == '\0') {
                robots_cache_put(s->db, host, "");
                body[0] = 0;
            } else if (rr.status_code >= 500) {
                robots_cache_put(s->db, host, "User-agent: *\nDisallow: /");
                snprintf(body, sizeof body, "User-agent: *\nDisallow: /");
            } else {
                snprintf(body, sizeof body, "%s", b);
                robots_cache_put(s->db, host, body);
            }
            fetch_result_free(&rr);
        } else {
            snprintf(body, sizeof body, "User-agent: *\nDisallow: /");
        }
    }
    return robots_allowed(body, path, "msearch");
}

/* ---------- host politeness (polling, ???1 in-flight per host) ---------- */

static void host_acquire(crawl_shared_t *s, const char *host) {
    ms_mutex_lock(&s->dbmu);
    for (;;) {
        if (s->cancel && *s->cancel) { ms_mutex_unlock(&s->dbmu); return; }
        int delay = 0, infl = 0; long long last = 0;
        host_state_get(s->db, host, &delay, &last, &infl);
        if (delay <= 0) delay = s->cfg.delay_ms > 0 ? s->cfg.delay_ms : 1000;
        long long now = now_ms();
        long long wait = last + delay - now;
        if (infl == 0 && wait <= 0) {
            host_state_set(s->db, host, delay, now, 1);
            s->in_flight++;
            ms_mutex_unlock(&s->dbmu);
            return;
        }
        ms_mutex_unlock(&s->dbmu);
        int ms = infl > 0 ? 50 : (int)(wait > 1000 ? 1000 : (wait > 0 ? wait : 50));
        ms_sleep(ms);
        ms_mutex_lock(&s->dbmu);
    }
}

static void host_release(crawl_shared_t *s, const char *host) {
    ms_mutex_lock(&s->dbmu);
    int delay = 0, infl = 0; long long last = 0;
    host_state_get(s->db, host, &delay, &last, &infl);
    host_state_set(s->db, host, delay, now_ms(), infl > 0 ? infl - 1 : 0);
    if (s->in_flight > 0) s->in_flight--;
    ms_mutex_unlock(&s->dbmu);
}

/* ---------- sitemap <loc> extraction ---------- */

static int extract_loc(const char *body, char out[][1024], int max) {
    int n = 0;
    const char *p = body;
    while (n < max) {
        const char *s = strstr(p, "<loc>");
        if (!s) break;
        s += 5;
        const char *e = strstr(s, "</loc>");
        if (!e) break;
        size_t l = (size_t)(e - s);
        if (l > 0 && l < 1024) { memcpy(out[n], s, l); out[n][l] = 0; n++; }
        p = e + 6;
    }
    return n;
}

static int is_sitemap(const char *ct, const char *url) {
    if (ct && (strstr(ct, "xml") || strstr(ct, "text/plain"))) return 1;
    size_t ul = strlen(url);
    if (ul > 4 && strcmp(url + ul - 4, ".xml") == 0) return 1;
    return 0;
}

static long edge_inbound(ms_db_t *db, const char *url) {
    sqlite3_stmt *st = NULL;
    long c = 0;
    if (sqlite3_prepare_v2(db_handle(db),
        "SELECT COUNT(*) FROM edge WHERE dst_url=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, url, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) c = sqlite3_column_int64(st, 0);
        sqlite3_finalize(st);
    }
    return c;
}

/* ---------- per-URL processing ---------- */

static void mark(crawl_shared_t *s, const char *url, int state, const char *err) {
    ms_mutex_lock(&s->dbmu);
    frontier_set_state(s->db, url, state, err);
    s->total++;
    ms_mutex_unlock(&s->dbmu);
    emit_progress(s, url);
}

/* Surface mode: a host with a large page budget is crawled shallow only. */
static int host_in_surface_mode(sqlite3 *h, const char *host) {
    sqlite3_stmt *st = NULL;
    int over = 0;
    if (sqlite3_prepare_v2(h,
        "SELECT COUNT(*) FROM page pg JOIN link l ON l.id=pg.link_id "
        "JOIN source s ON s.id=l.source_id JOIN domain d ON d.id=s.domain_id "
        "WHERE d.host=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, host ? host : "", -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) over = sqlite3_column_int(st, 0) > 500;
        sqlite3_finalize(st);
    }
    return over;
}

/* Read stored validators (ETag / Last-Modified) for a URL. */
static void read_page_validators(sqlite3 *h, const char *url, char *etag, size_t ecap,
                                 char *lm, size_t lcap) {
    etag[0] = 0; lm[0] = 0;
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v2(h,
        "SELECT p.etag, p.last_modified FROM link l JOIN page p ON p.link_id=l.id "
        "WHERE l.canonical_url=?", -1, &st, NULL) == SQLITE_OK) {
        sqlite3_bind_text(st, 1, url, -1, SQLITE_STATIC);
        if (sqlite3_step(st) == SQLITE_ROW) {
            const char *e = (const char *)sqlite3_column_text(st, 0);
            const char *m = (const char *)sqlite3_column_text(st, 1);
            if (e) snprintf(etag, ecap, "%s", e);
            if (m) snprintf(lm, lcap, "%s", m);
        }
        sqlite3_finalize(st);
    }
}

static void process_url(crawl_shared_t *s, const char *url, int depth) {
    urlparts_t up; parse_url(url, &up);

    if (!in_scope(s, up.host)) { mark(s, url, 4, "out of scope"); return; }
    if (!robots_check(s, up.host, up.scheme, up.path)) { mark(s, url, 4, "robots disallowed"); return; }

    fetch_result_t fr; char e[256] = {0};
    int f = -1, attempt = 0;
    size_t maxb = s->cfg.raw_max > 0 ? s->cfg.raw_max : 4u * 1024u * 1024u;
    char etag[256] = {0}, lm[64] = {0};
    read_page_validators(db_handle(s->db), url, etag, sizeof etag, lm, sizeof lm);
    for (;;) {
        host_acquire(s, up.host);
        f = fetch_url_cond(url, etag, lm, &fr, 15000, maxb, s->cancel, e, sizeof e);
        host_release(s, up.host);
        if (f == 0) break;
        attempt++;
        if (attempt >= 3 || (s->cancel && *s->cancel)) { mark(s, url, 3, e); return; }
        ms_sleep(1000 * attempt); /* linear backoff 1s, 2s */
    }

    /* 304 Not Modified: fresh; grow the recrawl interval. */
    if (fr.status_code == 304) {
        mark(s, url, 2, NULL);
        frontier_set_next_crawl(s->db, url, (long long)time(NULL) + 30LL * 86400);
        fetch_result_free(&fr);
        return;
    }

    /* Extract (capability-based; never hard-fails). */
    extract_result_t er; memset(&er, 0, sizeof er);
    int parse_status = 0; const char *parse_note = "";
    if (extract_content_ex(fr.content_type, fr.body, fr.body_len, &er,
                           &parse_status, &parse_note) != 0) {
        parse_status = 3; parse_note = "extract failed";
    }

    char pathkey[8]; first_seg(up.path, pathkey, sizeof pathkey);
    corpus_page_t page; memset(&page, 0, sizeof page);
    page.canonical_url = url;
    page.final_url = fr.final_url ? fr.final_url : url;
    page.title = er.title;
    page.status_code = (int)fr.status_code;
    page.content_type = fr.content_type;
    page.bytes = (long long)fr.body_len;
    page.content_hash = fr.content_hash;
    page.host = up.host;
    page.path_key = pathkey;
    page.passages = (const char *const *)er.passages;
    page.passage_count = er.passage_count;
    size_t rawlen = fr.body_len;
    if (rawlen > maxb) { rawlen = maxb; parse_note = "raw truncated"; }
    page.raw_body = fr.body;
    page.raw_len = rawlen;
    page.parse_status = parse_status;
    page.parse_note = parse_note;

    /* Build text for dedup sketches. */
    char textbuf[8192]; size_t to = 0;
    for (size_t i = 0; i < er.passage_count && to + 1 < sizeof textbuf; i++)
        to += (size_t)snprintf(textbuf + to, sizeof textbuf - to, "%s ", er.passages[i]);
    char coll[256]; collection_current(db_handle(s->db), coll, sizeof coll);

    ms_mutex_lock(&s->dbmu);
    int64_t page_id = 0;
    int dup = dedup_check(db_handle(s->db), textbuf, up.host, coll);
    if (dup) { s->skipped++; registry_mark_scraped(s->db, url, "duplicate"); }
    else {
        int rc = db_acquire_page(s->db, &page, &page_id);
        if (rc == 0) {
            s->added++; registry_mark_scraped(s->db, url, "ok");
            if (page_id > 0) {
                collection_label(db_handle(s->db), page_id, coll);
                dedup_record(db_handle(s->db), page_id, textbuf);
                dedup_strip_boilerplate(db_handle(s->db), page_id, up.host, coll);
                compact_raw_body(db_handle(s->db), page_id);
                sqlite3_stmt *u2 = NULL;
                if (sqlite3_prepare_v2(db_handle(s->db),
                    "UPDATE page SET etag=?, last_modified=? WHERE id=?", -1, &u2, NULL) == SQLITE_OK) {
                    sqlite3_bind_text(u2, 1, fr.etag ? fr.etag : "", -1, SQLITE_STATIC);
                    sqlite3_bind_text(u2, 2, fr.last_modified ? fr.last_modified : "", -1, SQLITE_STATIC);
                    sqlite3_bind_int64(u2, 3, page_id);
                    sqlite3_step(u2);
                    sqlite3_finalize(u2);
                }
                frontier_set_next_crawl(s->db, url, (long long)time(NULL) + 86400);
            }
        } else s->skipped++;
    }
    ms_mutex_unlock(&s->dbmu);

    /* Enqueue same-scope links (surface-mode hosts stay shallow). */
    int surface = host_in_surface_mode(db_handle(s->db), up.host);
    if (depth < s->cfg.max_depth && !(surface && depth >= 1)) {
        char links[32][1024];
        int nl = extract_links(page.final_url, links, 32);
        for (int i = 0; i < nl; i++) {
            char full[1024];
            if (links[i][0] == '/') snprintf(full, sizeof full, "%s://%s%s", up.scheme, up.host, links[i]);
            else snprintf(full, sizeof full, "%s", links[i]);
            char fc[1024];
            if (url_canonicalize(full, fc, sizeof fc) != 0) continue;
            urlparts_t lf; parse_url(fc, &lf);
            if (!in_scope(s, lf.host)) continue;
            ms_mutex_lock(&s->dbmu);
            registry_upsert(s->db, fc, lf.host, page.title, NULL, NULL, NULL, "crawl", depth + 1);
            edge_add(s->db, url, fc);
            long inbound = edge_inbound(s->db, fc);
            double prio = 1000.0 / (double)(depth + 1) + (double)inbound;
            frontier_enqueue(s->db, fc, depth + 1, prio);
            ms_mutex_unlock(&s->dbmu);
        }
    }

    /* Ingest sitemap <loc> entries as high-priority seeds. */
    if (is_sitemap(fr.content_type, page.final_url)) {
        char locs[64][1024];
        int nloc = extract_loc((const char *)fr.body, locs, 64);
        for (int i = 0; i < nloc; i++) {
            char fc[1024];
            if (url_canonicalize(locs[i], fc, sizeof fc) != 0) continue;
            urlparts_t lf; parse_url(fc, &lf);
            if (!in_scope(s, lf.host)) continue;
            ms_mutex_lock(&s->dbmu);
            frontier_enqueue(s->db, fc, depth, 100000.0);
            ms_mutex_unlock(&s->dbmu);
        }
    }

    mark(s, url, 2, NULL);
    emit_progress(s, url);
    extract_result_free(&er);
    fetch_result_free(&fr);
}

/* ---------- worker threads ---------- */

static void *worker_main(void *arg) {
    crawl_shared_t *s = arg;
    for (;;) {
        if (s->cancel && *s->cancel) break;
        char url[1024]; int depth = 0;
        ms_mutex_lock(&s->dbmu);
        int got = frontier_pop_batch(s->db, &url, &depth, 1);
        ms_mutex_unlock(&s->dbmu);
        if (!got) break;
        process_url(s, url, depth);
    }
    return NULL;
}

/* ---------- entry points ---------- */

static void cfg_defaults(crawl_cfg_t *c) {
    memset(c, 0, sizeof *c);
    c->max_depth = 4;
    c->max_pages = 500;
    c->workers = 6;
    c->delay_ms = 1000;
    c->raw_max = 4u * 1024u * 1024u;
    c->scope = "host";
    const char *e;
    if ((e = getenv("MSEARCH_CRAWL_DEPTH")) && *e) c->max_depth = atoi(e);
    if ((e = getenv("MSEARCH_CRAWL_MAX_PAGES")) && *e) c->max_pages = atoi(e);
    if ((e = getenv("MSEARCH_CRAWL_WORKERS")) && *e) c->workers = atoi(e);
    if ((e = getenv("MSEARCH_CRAWL_DELAY_MS")) && *e) c->delay_ms = atoi(e);
    if ((e = getenv("MSEARCH_RAW_MAX_BYTES")) && *e) c->raw_max = (size_t)strtoull(e, NULL, 10);
    if (c->workers < 1) c->workers = 1;
    if (c->max_pages < 1) c->max_pages = 1;
}

static void run_pool(crawl_shared_t *s, int nthreads) {
    if (nthreads > 32) nthreads = 32;
    int started = 0;
#ifdef _WIN32
    nthreads = 1; /* no pthread pool on Windows; serial fallback */
    started = 0;
#else
    pthread_t th[32];
    for (int i = 0; i < nthreads; i++) {
        if (pthread_create(&th[i], NULL, worker_main, s) == 0) started++;
    }
#endif
    if (started == 0) {
        worker_main(s); /* serial */
    }
#ifndef _WIN32
    else {
        for (int i = 0; i < started; i++) pthread_join(th[i], NULL);
    }
#endif
}

static int crawl_setup(const char *seed, const crawl_cfg_t *cfg, crawl_shared_t *s,
                       crawl_progress_fn2 on_progress, void *ctx,
                       volatile int *cancel, int enqueue_seed) {
    crawl_cfg_t c;
    if (cfg) c = *cfg; else cfg_defaults(&c);

    const char *mem = getenv("MSEARCH_MEMORY");
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem && mem[0] ? mem : "memory.db", &db) != 0) return 1;
    frontier_reset_active(db);

    memset(s, 0, sizeof *s);
    s->db = db; s->cfg = c; s->cancel = cancel;
    s->progress = on_progress; s->pctx = ctx;
    s->start_ms = now_ms();
    ms_mutex_init(&s->dbmu, NULL);

    char canon[1024];
    if (enqueue_seed) {
        if (!seed || url_canonicalize(seed, canon, sizeof canon) != 0) { ms_mutex_destroy(&s->dbmu); db_close(db); return 1; }
        urlparts_t up; parse_url(canon, &up);
        snprintf(s->host0, sizeof s->host0, "%s", up.host);
        snprintf(s->scheme0, sizeof s->scheme0, "%s", up.scheme[0] ? up.scheme : "https");
        registrable_domain(up.host, s->domain0, sizeof s->domain0);
        long long run_id = 0;
        crawl_run_start(db, canon, &run_id);
        s->run_id = run_id;
        frontier_enqueue(db, canon, 0, 1000000.0);
    }
    return 0;
}

int crawl_site_ex(const char *seed, const crawl_cfg_t *cfg,
                  crawl_progress_fn2 on_progress, void *ctx,
                  volatile int *cancel) {
    if (!seed || !seed[0]) return 1;
    crawl_shared_t s;
    if (crawl_setup(seed, cfg, &s, on_progress, ctx, cancel, 1) != 0) return 1;
    int nthreads = s.cfg.workers;
    run_pool(&s, nthreads);
    const char *status = (s.cancel && *s.cancel) ? "cancelled" : "done";
    crawl_run_finish(s.db, s.run_id, s.total, s.added, status);
    emit_progress(&s, NULL);
    ms_mutex_destroy(&s.dbmu);
    db_close(s.db);
    return 0;
}

int crawl_drain(const crawl_cfg_t *cfg, crawl_progress_fn2 on_progress, void *ctx,
                volatile int *cancel) {
    crawl_shared_t s;
    if (crawl_setup(NULL, cfg, &s, on_progress, ctx, cancel, 0) != 0) return 1;
    frontier_enqueue_due(s.db); /* freshness: re-enqueue due recrawls */
    run_pool(&s, s.cfg.workers);
    emit_progress(&s, NULL);
    ms_mutex_destroy(&s.dbmu);
    db_close(s.db);
    return 0;
}

int crawl_site(const char *seed, int max_depth, int max_pages, const char *dataset,
               crawl_progress_fn on_progress, void *ctx, volatile int *cancel) {
    (void)dataset;
    crawl_cfg_t c;
    cfg_defaults(&c);
    c.max_depth = max_depth > 0 ? max_depth : c.max_depth;
    c.max_pages = max_pages > 0 ? max_pages : c.max_pages;
    /* Adapt the legacy callback to the rich one. */
    crawl_progress_fn2 wrap = NULL;
    (void)wrap;
    /* Call crawl_site_ex with no rich progress; legacy callers get a simple summary. */
    int rc = crawl_site_ex(seed, &c, NULL, ctx, cancel);
    if (rc == 0 && on_progress) on_progress(0, 0, 0, ctx);
    return rc;
}

