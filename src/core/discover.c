#define _GNU_SOURCE
#include "discover.h"
#include "db.h"
#include "fetch.h"
#include "extract.h"
#include "url.h"
#include "ms_compat.h"
#include <curl/curl.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { char url[1024]; int depth; } ditem_t;
typedef struct { ditem_t *v; size_t n, cap; } dqueue_t;

static void qpush(dqueue_t *q, const char *url, int depth) {
    if (q->n == q->cap) {
        size_t nc = q->cap ? q->cap * 2 : 32;
        ditem_t *p = realloc(q->v, nc * sizeof *p);
        if (!p) return;
        q->v = p; q->cap = nc;
    }
    snprintf(q->v[q->n].url, sizeof q->v[q->n].url, "%s", url);
    q->v[q->n].depth = depth;
    q->n++;
}

typedef struct { char host[256]; char scheme[16]; char path[1024]; } dparts_t;

static void parse_url(const char *url, dparts_t *p) {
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

static const char *MULTI_SUFFIX[] = {
    "co.uk","org.uk","ac.uk","gov.uk","com.au","net.au","org.au","co.jp","co.nz",
    "co.za","com.br","com.cn","com.mx","co.in","co.kr","com.sg","com.hk", NULL
};

static void registrable_domain(const char *host, char *out, size_t osz) {
    const char *dot1 = strrchr(host, '.');
    if (!dot1) { snprintf(out, osz, "%s", host); return; }
    const char *label_start = dot1;
    while (label_start > host && label_start[-1] != '.') label_start--;
    if (label_start > host) {
        for (int i = 0; MULTI_SUFFIX[i]; i++) {
            if (strlen(label_start) == strlen(MULTI_SUFFIX[i]) &&
                strcasecmp(label_start, MULTI_SUFFIX[i]) == 0) {
                const char *dot3 = NULL;
                for (const char *q = label_start - 1; q >= host; q--)
                    if (*q == '.') { dot3 = q; break; }
                if (dot3) label_start = dot3 + 1;
                break;
            }
        }
    }
    snprintf(out, osz, "%s", label_start);
}

static int in_scope(const char *host, const char *host0, const char *domain0,
                    const char *scope, int allow_external) {
    if (allow_external) return 1;
    if (scope && strcmp(scope, "domain") == 0) {
        char a[256], b[256];
        registrable_domain(host, a, sizeof a);
        registrable_domain(domain0, b, sizeof b);
        return strcasecmp(a, b) == 0;
    }
    return strcasecmp(host, host0) == 0;
}

static int robots_check(ms_db_t *db, const char *host, const char *scheme,
                        const char *path, volatile int *cancel) {
    char body[8192]; long long ts = 0;
    int r = robots_cache_get(db, host, body, sizeof body, &ts);
    if (r == 0) {
        char rb[2048];
        snprintf(rb, sizeof rb, "%s://%s/robots.txt", scheme, host);
        fetch_result_t rr; char e[128] = {0};
        int f = fetch_url(rb, &rr, 5000, 262144, cancel, e, sizeof e);
        if (f == 0) {
            const char *b = rr.body ? (const char *)rr.body : "";
            if (rr.status_code == 404 || rr.status_code == 0 || b[0] == '\0') {
                robots_cache_put(db, host, ""); body[0] = 0;
            } else if (rr.status_code >= 500) {
                robots_cache_put(db, host, "User-agent: *\nDisallow: /");
                snprintf(body, sizeof body, "User-agent: *\nDisallow: /");
            } else {
                snprintf(body, sizeof body, "%s", b);
                robots_cache_put(db, host, body);
            }
            fetch_result_free(&rr);
        } else {
            snprintf(body, sizeof body, "User-agent: *\nDisallow: /");
        }
    }
    return robots_allowed(body, path, "msearch");
}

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

/* Enqueue Sitemap: URLs declared in a host's robots.txt (already cached). */
static void enqueue_robots_sitemaps(ms_db_t *db, dqueue_t *q, const char *host, int depth) {
    char body[8192]; long long ts = 0;
    if (robots_cache_get(db, host, body, sizeof body, &ts) != 0) return;
    const char *p = body;
    while ((p = strstr(p, "Sitemap:")) != NULL) {
        p += 8;
        while (*p == ' ' || *p == '\t') p++;
        const char *e = p;
        while (*e && *e != '\n' && *e != '\r') e++;
        size_t l = (size_t)(e - p);
        if (l > 0 && l < 1024) { char u[1024]; memcpy(u, p, l); u[l] = 0; qpush(q, u, depth); }
        p = e;
    }
}

int discover_site(const char *seed, int max_pages, const char *scope,
                  int allow_external, crawl_progress_fn2 on_progress, void *ctx,
                  volatile int *cancel) {
    if (!seed || !seed[0]) return 1;
    if (max_pages <= 0) max_pages = 200;

    const char *mem = getenv("MSEARCH_MEMORY");
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(mem && mem[0] ? mem : "memory.db", &db) != 0) return 1;

    char canon[1024];
    if (url_canonicalize(seed, canon, sizeof canon) != 0) { db_close(db); return 1; }
    dparts_t up; parse_url(canon, &up);
    char host0[256], domain0[256];
    snprintf(host0, sizeof host0, "%s", up.host);
    registrable_domain(up.host, domain0, sizeof domain0);

    dqueue_t q = {0};
    qpush(&q, canon, 0);
    /* Proactively seed /sitemap.xml so its <loc> URLs are harvested. */
    {
        char sm[1024];
        snprintf(sm, sizeof sm, "%s://%s/sitemap.xml", up.scheme, up.host);
        qpush(&q, sm, 0);
    }
    char seen[512][1024]; int nseen = 0;
    int total = 0, added = 0;
    long long start = 0;
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    start = (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;

    while (q.n > 0 && total < max_pages) {
        if (cancel && *cancel) break;
        ditem_t it = q.v[--q.n];
        total++;
        int dup = 0;
        for (int i = 0; i < nseen; i++) if (strcmp(seen[i], it.url) == 0) { dup = 1; break; }
        if (dup) continue;
        if (nseen < 512) snprintf(seen[nseen++], 1024, "%s", it.url);

        dparts_t ip; parse_url(it.url, &ip);
        if (!in_scope(ip.host, host0, domain0, scope, allow_external)) continue;
        if (!robots_check(db, ip.host, ip.scheme, ip.path, cancel)) continue;
        enqueue_robots_sitemaps(db, &q, ip.host, it.depth);

        fetch_result_t fr; char e[128] = {0};
        if (fetch_url(it.url, &fr, 15000, 4u * 1024u * 1024u, cancel, e, sizeof e) != 0) continue;

        /* harvest outlinks + anchors into the registry (no corpus page) */
        char links[32][1024];
        int nl = extract_links(fr.final_url ? fr.final_url : it.url, links, 32);
        for (int i = 0; i < nl; i++) {
            char full[1024];
            if (links[i][0] == '/') snprintf(full, sizeof full, "%s://%s%s", ip.scheme, ip.host, links[i]);
            else snprintf(full, sizeof full, "%s", links[i]);
            char fc[1024];
            if (url_canonicalize(full, fc, sizeof fc) != 0) continue;
            dparts_t lf; parse_url(fc, &lf);
            if (!in_scope(lf.host, host0, domain0, scope, allow_external)) continue;
            int ins = registry_upsert(db, fc, lf.host, fr.title, NULL, NULL, NULL, "discovery", it.depth + 1);
            if (ins == 1) added++;
            qpush(&q, fc, it.depth + 1);
        }
        /* sitemap <loc> as high-priority seeds */
        char locs[64][1024];
        int nloc = extract_loc((const char *)fr.body, locs, 64);
        for (int i = 0; i < nloc; i++) {
            char fc[1024];
            if (url_canonicalize(locs[i], fc, sizeof fc) != 0) continue;
            dparts_t lf; parse_url(fc, &lf);
            if (!in_scope(lf.host, host0, domain0, scope, allow_external)) continue;
            int ins = registry_upsert(db, fc, lf.host, NULL, NULL, NULL, NULL, "sitemap", it.depth);
            if (ins == 1) added++;
            qpush(&q, fc, it.depth);
        }
        fetch_result_free(&fr);

        if (on_progress) {
            struct timespec t2; clock_gettime(CLOCK_MONOTONIC, &t2);
            long long now = (long long)t2.tv_sec * 1000 + t2.tv_nsec / 1000000;
            crawl_progress_t p; memset(&p, 0, sizeof p);
            p.added = added; p.total = total;
            p.pages_per_sec = (now - start) > 0 ? total / ((now - start) / 1000.0) : 0.0;
            on_progress(&p, ctx);
        }
    }
    free(q.v);
    db_close(db);
    return 0;
}