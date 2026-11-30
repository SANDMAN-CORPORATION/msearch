#define _GNU_SOURCE
#include "crawl.h"
#include "fetch.h"
#include "extract.h"
#include "db.h"
#include "url.h"
#include "ms_compat.h"
#include <curl/curl.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct { char url[1024]; int depth; } item_t;
typedef struct { item_t *v; size_t n, cap; } queue_t;

static void qpush(queue_t *q, const char *url, int depth) {
    if (q->n == q->cap) { size_t nc=q->cap?q->cap*2:32; item_t *p=realloc(q->v,nc*sizeof *p); if(!p)return; q->v=p; q->cap=nc; }
    snprintf(q->v[q->n].url, sizeof q->v[q->n].url, "%s", url);
    q->v[q->n].depth = depth; q->n++;
}

static void host_of(const char *url, char *host, size_t hsz, char *path_key, size_t psz) {
    host[0]=0; path_key[0]='/';
    CURLU *u = curl_url();
    if (u && curl_url_set(u, CURLUPART_URL, url, 0) == CURLUE_OK) {
        char *hh=NULL,*pp=NULL;
        if (curl_url_get(u, CURLUPART_HOST, &hh, 0)==CURLUE_OK && hh){ snprintf(host,hsz,"%s",hh); for(char*x=host;*x;x++)*x=(char)tolower((unsigned char)*x); curl_free(hh); }
        if (curl_url_get(u, CURLUPART_PATH, &pp, 0)==CURLUE_OK && pp){ if(pp[0]=='/'&&pp[1]){ const char*s=pp+1; const char*sl=strchr(s,'/'); size_t l=sl?(size_t)(sl-s):strlen(s); if(l>0&&l<psz){memcpy(path_key,s,l);path_key[l]=0;} } curl_free(pp); }
        curl_url_cleanup(u);
    }
}

int crawl_site(const char *seed, int max_depth, int max_pages, const char *dataset,
               crawl_progress_fn on_progress, void *ctx, volatile int *cancel) {
    if (!seed || !seed[0]) return 1;
    (void)dataset; (void)ctx;
    ms_db_t *db = NULL;
    if (db_corpus_open_rw(getenv("MSEARCH_MEMORY") ? getenv("MSEARCH_MEMORY") : "memory.db", &db) != 0) return 1;
    sqlite3 *h = db_handle(db);

    char canon[1024];
    if (url_canonicalize(seed, canon, sizeof canon) != 0) { db_close(db); return 1; }
    char host0[256]; host_of(canon, host0, sizeof host0, (char[8]){0}, 8);

    queue_t q = {0};
    qpush(&q, canon, 0);
    char seen[256][1024]; int nseen = 0;
    int added = 0, skipped = 0, total = 0;
    char robots[8192] = {0};
    int robots_loaded = 0;

    while (q.n > 0 && total < max_pages) {
        if (cancel && *cancel) break;
        item_t it = q.v[--q.n];
        total++;
        /* dedup */
        int dup = 0;
        for (int i=0;i<nseen;i++) if (strcmp(seen[i], it.url)==0){dup=1;break;}
        if (dup) { skipped++; continue; }
        if (nseen < 256) snprintf(seen[nseen++], 1024, "%s", it.url);

        /* robots (once per host) */
        if (!robots_loaded) {
            char rb[2048]; snprintf(rb,sizeof rb,"%s://%s/robots.txt", strncmp(canon,"https",5)==0?"https":"http", host0);
            fetch_result_t rr; char e[128]={0};
            if (fetch_url(rb,&rr,5000,262144,(volatile int*)cancel,e,sizeof e)==0 && rr.body){ snprintf(robots,sizeof robots,"%s",rr.body); fetch_result_free(&rr); }
            robots_loaded = 1;
        }
        char pth[1024]; { char h2[256]; host_of(it.url,h2,sizeof h2,pth,sizeof pth); }
        if (!robots_allowed(robots, pth, "msearch")) { skipped++; continue; }

        fetch_result_t fr; char e[128]={0};
        if (fetch_url(it.url,&fr,15000,4u*1024u*1024u,(volatile int*)cancel,e,sizeof e)!=0){ skipped++; continue; }
        extract_result_t er;
        if (extract_content(fr.content_type,fr.body,fr.body_len,&er)!=0){ fetch_result_free(&fr); skipped++; continue; }

        char host[256],pk[8]; host_of(it.url,host,sizeof host,pk,sizeof pk);
        corpus_page_t page; memset(&page,0,sizeof page);
        page.canonical_url=it.url; page.final_url=fr.final_url; page.title=er.title;
        page.status_code=(int)fr.status_code; page.content_type=fr.content_type;
        page.bytes=(long long)fr.body_len; page.content_hash=fr.content_hash;
        page.host=host; page.path_key=pk; page.passages=(const char*const*)er.passages; page.passage_count=er.passage_count;
        int rc = db_acquire_page(db,&page,NULL);
        if (rc==0) added++; else skipped++;

        /* enqueue same-host links */
        if (it.depth < max_depth) {
            char links[16][1024];
            int nl = extract_links(fr.final_url, links, 16);
            for (int i=0;i<nl;i++){
                char full[1024];
                if (links[i][0]=='/') snprintf(full,sizeof full,"%s://%s%s", strncmp(canon,"https",5)==0?"https":"http", host0, links[i]);
                else snprintf(full,sizeof full,"%s", links[i]);
                char fc[1024]; if (url_canonicalize(full,fc,sizeof fc)!=0) continue;
                char fh[256]; host_of(fc,fh,sizeof fh,(char[8]){0},8);
                if (strcmp(fh,host0)==0) qpush(&q, fc, it.depth+1);
            }
        }
        extract_result_free(&er);
        fetch_result_free(&fr);
        usleep(1000000); /* ~1 req/sec */
        if (on_progress) on_progress(added, skipped, total, ctx);
    }
    free(q.v);
    db_close(db);
    return 0;
}