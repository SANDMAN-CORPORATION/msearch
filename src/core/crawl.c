#define _GNU_SOURCE
#include "crawl.h"
#include "fetch.h"
#include "extract.h"
#include "db.h"
#include "collections.h"
#include "dedup.h"
#include "evidence.h"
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
#else
#include <process.h>
#endif

static long ms_getpid(void) {
#ifdef _WIN32
    return (long)_getpid();
#else
    return (long)getpid();
#endif
}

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

/* ---------- shared crawl state ---------- */

typedef struct {
    ms_db_t *db;
    crawl_cfg_t cfg;
    char host0[256];
    char domain0[256];
    char scheme0[8];
    int added, skipped, total, in_flight, active_hosts;
    long long start_ms;
    long long deadline_ms;
    long long last_progress_ms;
    long long run_id;
    int max_pages_hit;
    int claimed;
    int budget_hit;
    long long total_bytes;
    char owner[64];
    ms_mutex_t dbmu;
    volatile int *cancel;
    crawl_progress_fn2 progress;
    void *pctx;
} crawl_shared_t;

static long long remaining_ms(crawl_shared_t *s) {
    if (!s || s->deadline_ms <= 0) return -1; /* -1 = no deadline */
    long long r = s->deadline_ms - now_ms();
    return r < 0 ? 0 : r;
}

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

/* Scope check for a frontier entry. `scope` is the entry's own persisted scope:
   "external" (any host), "host" (exact host), or "domain" (registrable domain). */
static int in_scope_entry(crawl_shared_t *s, const char *scope, const char *value,
                          const char *host) {
    (void)s;
    if (!scope || !scope[0] || strcmp(scope, "external") == 0) return 1;
    if (strcmp(scope, "domain") == 0) {
        char a[256], b[256];
        url_registrable_domain(host, a, sizeof a);
        url_registrable_domain(value ? value : "", b, sizeof b);
        return strcasecmp(a, b) == 0;
    }
    /* default: host */
    return value && value[0] && strcasecmp(host, value) == 0;
}

/* ---------- robots ---------- */

static int robots_check(crawl_shared_t *s, const char *host, const char *scheme,
                        const char *path) {
    char body[8192]; long long ts = 0;
    int r = robots_cache_get(s->db, host, body, sizeof body, &ts);
    long long now = (long long)time(NULL);
    /* Reuse a cached copy only while it is fresh (24h TTL). */
    int fresh = (r == 1) && (now - ts <= 86400);
    if (!fresh) {
        char rb[2048];
        snprintf(rb, sizeof rb, "%s://%s/robots.txt", scheme, host);
        fetch_result_t rr; char e[128] = {0};
        int f = fetch_url(rb, &rr, (remaining_ms(s) >= 0 && remaining_ms(s) < 5000) ? (long)remaining_ms(s) : 5000, 262144, s->cancel, e, sizeof e);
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

/* Persisted wall-clock milliseconds (survive reboot; monotonic only for elapsed). */
static long long wall_ms(void) { return (long long)time(NULL) * 1000; }

static int host_acquire(crawl_shared_t *s, const char *host) {
    int delay = s->cfg.delay_ms > 0 ? s->cfg.delay_ms : 1000;
    for (;;) {
        if (s->cancel && *s->cancel) return 0;
        long long last = 0;
        int rc = host_lease_acquire(s->db, host, s->owner, delay, &last);
        if (rc == 1) {
            ms_mutex_lock(&s->dbmu);
            s->in_flight++;
            ms_mutex_unlock(&s->dbmu);
            return 1;
        }
        if (rc < 0) return 0; /* error -> treat as cancelled */
        /* denied: wait briefly and retry */
        ms_sleep(50);
    }
}

static void host_release(crawl_shared_t *s, const char *host) {
    host_lease_release(s->db, host, s->owner);
    ms_mutex_lock(&s->dbmu);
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
    frontier_set_state(s->db, url, state, err, s->owner);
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

static void process_url(crawl_shared_t *s, const char *url, int depth,
                        const char *scope, const char *value, const char *owner) {
    /* Heartbeat: keep the run alive for crash-recovery purposes. */
    if (s->run_id > 0) {
        sqlite3_stmt *hb = NULL;
        if (sqlite3_prepare_v2(db_handle(s->db), "UPDATE crawl_run SET heartbeat_at=? WHERE id=?", -1, &hb, NULL) == SQLITE_OK) {
            sqlite3_bind_int64(hb, 1, (long long)time(NULL));
            sqlite3_bind_int64(hb, 2, s->run_id);
            sqlite3_step(hb); sqlite3_finalize(hb);
        }
    }
    urlparts_t up; parse_url(url, &up);

    if (!in_scope_entry(s, scope, value, up.host)) { mark(s, url, 4, "out of scope"); return; }
    if (!robots_check(s, up.host, up.scheme, up.path)) { mark(s, url, 4, "robots disallowed"); return; }

    fetch_result_t fr; char e[256] = {0};
    int f = -1, attempt = 0;
    size_t maxb = s->cfg.raw_max > 0 ? s->cfg.raw_max : 4u * 1024u * 1024u;
    /* Strict byte budget: reserve allowance before fetching. */
    if (s->cfg.max_bytes > 0) {
        ms_mutex_lock(&s->dbmu);
        long long remaining = (long long)s->cfg.max_bytes - s->total_bytes;
        if (remaining <= 0) { ms_mutex_unlock(&s->dbmu); mark(s, url, 4, "byte budget exhausted"); return; }
        if ((long long)maxb > remaining) maxb = (size_t)remaining;
        s->total_bytes += (long long)maxb; /* reserve */
        ms_mutex_unlock(&s->dbmu);
    }
    char etag[256] = {0}, lm[64] = {0};
    read_page_validators(db_handle(s->db), url, etag, sizeof etag, lm, sizeof lm);
    for (;;) {
        /* Time budget: if exhausted, stop. */
        long long rem = remaining_ms(s);
        if (rem >= 0 && rem <= 0) {
            if (s->cfg.max_bytes > 0) { ms_mutex_lock(&s->dbmu); s->total_bytes -= (long long)maxb; ms_mutex_unlock(&s->dbmu); }
            mark(s, url, 4, "time budget exhausted");
            return;
        }
        /* Renew the lease; if it was lost/reclaimed, do not fetch or mark. */
        if (!frontier_touch(s->db, url, owner)) {
            if (s->cfg.max_bytes > 0) { ms_mutex_lock(&s->dbmu); s->total_bytes -= (long long)maxb; ms_mutex_unlock(&s->dbmu); }
            return;
        }
        if (!host_acquire(s, up.host)) {
            if (s->cfg.max_bytes > 0) { ms_mutex_lock(&s->dbmu); s->total_bytes -= (long long)maxb; ms_mutex_unlock(&s->dbmu); }
            return;
        } /* cancelled while waiting for slot */
        long fetch_to = 15000;
        long long r2 = remaining_ms(s);
        if (r2 >= 0) {
            if (r2 <= 0) { fetch_to = 1; }
            else if (r2 < fetch_to) fetch_to = (long)r2;
        }
        f = fetch_url_cond(url, etag, lm, &fr, fetch_to, maxb, s->cancel, e, sizeof e);
        host_release(s, up.host);
        if (f == 0) break;
        attempt++;
        if (attempt >= 3 || (s->cancel && *s->cancel)) {
            if (s->cfg.max_bytes > 0) {
                ms_mutex_lock(&s->dbmu);
                s->total_bytes -= (long long)maxb;
                ms_mutex_unlock(&s->dbmu);
            }
            mark(s, url, 3, e);
            /* Retry scheduling with exponential backoff (0 = exhausted). */
            int a = frontier_attempts(s->db, url);
            long long next = 0;
            if (a > 0 && a < 5) {
                long long base = 60, cap = 3600;
                long long back = base;
                for (int i = 1; i < a; i++) { back *= 2; if (back > cap) { back = cap; break; } }
                next = (long long)time(NULL) + back;
            }
            frontier_set_next_crawl(s->db, url, next);
            return;
        }
        long long r3 = remaining_ms(s);
        long sleep_ms = 1000 * attempt;
        if (r3 >= 0 && r3 < sleep_ms) sleep_ms = (long)r3;
        if (sleep_ms > 0) ms_sleep(sleep_ms);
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
                page_snapshot_insert(db_handle(s->db), page_id, fr.content_hash, 1, NULL);
                claims_extract_for_page(db_handle(s->db), page_id);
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

    /* Reconcile byte budget reservation with actual bytes fetched. */
    if (s->cfg.max_bytes > 0) {
        ms_mutex_lock(&s->dbmu);
        s->total_bytes += (long long)fr.body_len - (long long)maxb;
        ms_mutex_unlock(&s->dbmu);
    } else {
        ms_mutex_lock(&s->dbmu);
        s->total_bytes += (long long)fr.body_len;
        ms_mutex_unlock(&s->dbmu);
    }

    /* Enqueue same-scope links (surface-mode hosts stay shallow). */
    int surface = host_in_surface_mode(db_handle(s->db), up.host);
    if (depth < s->cfg.max_depth && !(surface && depth >= 1)) {
        char links[32][1024];
        int nl = extract_links(fr.body ? (const char *)fr.body : "", links, 32);
        for (int i = 0; i < nl; i++) {
            char full[1024];
            /* Resolve relative references against the page's final URL. */
            if (url_resolve(page.final_url, links[i], full, sizeof full) != 0) continue;
            char fc[1024];
            if (url_canonicalize(full, fc, sizeof fc) != 0) continue;
            urlparts_t lf; parse_url(fc, &lf);
            if (!in_scope_entry(s, scope, value, lf.host)) continue;
            ms_mutex_lock(&s->dbmu);
            registry_upsert(s->db, fc, lf.host, page.title, NULL, NULL, NULL, "crawl", depth + 1);
            edge_add(s->db, url, fc);
            long inbound = edge_inbound(s->db, fc);
            double prio = 1000.0 / (double)(depth + 1) + (double)inbound;
            frontier_enqueue_scoped(s->db, fc, depth + 1, prio, scope, value);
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
            if (!in_scope_entry(s, scope, value, lf.host)) continue;
            ms_mutex_lock(&s->dbmu);
            frontier_enqueue_scoped(s->db, fc, depth, 100000.0, scope, value);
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
        char scope[16] = {0}, value[256] = {0};
        ms_mutex_lock(&s->dbmu);
        /* Enforce shared page / time / byte budgets across all workers. */
        long long elapsed_s = (now_ms() - s->start_ms) / 1000;
        if (s->claimed >= s->cfg.max_pages ||
            (s->cfg.max_seconds > 0 && elapsed_s > s->cfg.max_seconds) ||
            (s->cfg.max_bytes > 0 && s->total_bytes >= s->cfg.max_bytes)) {
            s->budget_hit = 1;
            ms_mutex_unlock(&s->dbmu);
            break;
        }
        int got = frontier_pop_batch(s->db, &url, &depth, &scope, &value, s->owner, 1);
        if (got > 0) s->claimed += got;
        ms_mutex_unlock(&s->dbmu);
        if (!got) break;
        process_url(s, url, depth, scope, value, s->owner);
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
    c->max_seconds = 0;
    c->max_bytes = 0;
    const char *e;
    if ((e = getenv("MSEARCH_CRAWL_DEPTH")) && *e) c->max_depth = atoi(e);
    if ((e = getenv("MSEARCH_CRAWL_MAX_PAGES")) && *e) c->max_pages = atoi(e);
    if ((e = getenv("MSEARCH_CRAWL_WORKERS")) && *e) c->workers = atoi(e);
    if ((e = getenv("MSEARCH_CRAWL_DELAY_MS")) && *e) c->delay_ms = atoi(e);
    if ((e = getenv("MSEARCH_RAW_MAX_BYTES")) && *e) c->raw_max = (size_t)strtoull(e, NULL, 10);
    if ((e = getenv("MSEARCH_CRAWL_MAX_SECONDS")) && *e) c->max_seconds = atoi(e);
    if ((e = getenv("MSEARCH_CRAWL_MAX_BYTES")) && *e) c->max_bytes = (long long)strtoull(e, NULL, 10);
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
    int nstarted = 0;
    for (int i = 0; i < nthreads; i++) {
        if (pthread_create(&th[nstarted], NULL, worker_main, s) == 0) {
            nstarted++;
        }
    }
    started = nstarted;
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

static long g_wc = 0;
static void make_owner(char *out, size_t cap) {
    unsigned long nonce = (unsigned long)time(NULL) ^ ((unsigned long)ms_getpid() << 16);
    snprintf(out, cap, "%ld-%ld-%lx", ms_getpid(), g_wc++, nonce);
}

static int crawl_setup(const char *seed, const crawl_cfg_t *cfg, crawl_shared_t *s,
                       crawl_progress_fn2 on_progress, void *ctx,
                       volatile int *cancel, int enqueue_seed) {
    crawl_cfg_t c;
    if (cfg) c = *cfg; else cfg_defaults(&c);

    const char *mem = getenv("MSEARCH_MEMORY");
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem && mem[0] ? mem : "memory.db", &db) != 0) return 1;
    /* Crash recovery: reclaim expired leases, mark interrupted runs, reset stale
       in-flight host counters. Stale-only so a live peer is never clobbered. */
    frontier_reset_active(db);
    crawl_run_mark_interrupted(db);
    host_state_reset_stale(db);

    memset(s, 0, sizeof *s);
    s->db = db; s->cfg = c; s->cancel = cancel;
    s->progress = on_progress; s->pctx = ctx;
    s->start_ms = now_ms();
    if (c.max_seconds > 0) s->deadline_ms = s->start_ms + (long long)c.max_seconds * 1000LL;
    else s->deadline_ms = 0;
    make_owner(s->owner, sizeof s->owner);
    ms_mutex_init(&s->dbmu, NULL);

    char canon[1024];
    if (enqueue_seed) {
        if (!seed || url_canonicalize(seed, canon, sizeof canon) != 0) { ms_mutex_destroy(&s->dbmu); db_close(db); return 1; }
        urlparts_t up; parse_url(canon, &up);
        snprintf(s->host0, sizeof s->host0, "%s", up.host);
        snprintf(s->scheme0, sizeof s->scheme0, "%s", up.scheme[0] ? up.scheme : "https");
        url_registrable_domain(up.host, s->domain0, sizeof s->domain0);
        long long run_id = 0;
        crawl_run_start(db, canon, &run_id);
        s->run_id = run_id;
        { sqlite3_stmt *u = NULL;
          if (sqlite3_prepare_v2(db_handle(db), "UPDATE crawl_run SET worker_id=?,heartbeat_at=? WHERE id=?", -1, &u, NULL) == SQLITE_OK) {
              sqlite3_bind_text(u, 1, s->owner, -1, SQLITE_STATIC);
              sqlite3_bind_int64(u, 2, (long long)time(NULL));
              sqlite3_bind_int64(u, 3, run_id);
              sqlite3_step(u); sqlite3_finalize(u);
          } }
        /* Seed entry carries the run's scope so drain preserves isolation. */
        const char *scope_val = (strcmp(c.scope, "domain") == 0) ? s->domain0 : up.host;
        frontier_enqueue_scoped(db, canon, 0, 1000000.0, c.scope, scope_val);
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
    frontier_release_owned(s.db, s.owner);
    const char *status = (s.cancel && *s.cancel) ? "cancelled"
                       : (s.budget_hit ? "budget_exhausted" : "done");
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
    frontier_release_owned(s.db, s.owner);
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

