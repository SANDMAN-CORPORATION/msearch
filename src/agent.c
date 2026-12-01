#include "agent.h"
#include "query.h"
#include "rank.h"
#include "url.h"
#include "evidence.h"
#include "fetch.h"
#include "extract.h"
#include "model.h"
#include "ms_compat.h"
#include "ms_log.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

struct agent {
    ms_db_t *db;
    search_provider_t *provider;   /* borrowed */
    int turn_seq;
    char *last_user_text;
    volatile int *cancel_flag;
    int cancelled;
};

agent_t *agent_create(ms_db_t *db, search_provider_t *provider) {
    agent_t *a = calloc(1, sizeof *a);
    if (!a) return NULL;
    a->db = db;
    a->provider = provider;
    a->turn_seq = 0;
    return a;
}

void agent_destroy(agent_t *a) {
    if (!a) return;
    free(a->last_user_text);
    free(a);
}

void agent_set_cancel_flag(agent_t *a, volatile int *f) { a->cancel_flag = f; }
void agent_cancel(agent_t *a) { if (a) a->cancelled = 1; }

static int cancelled(agent_t *a) {
    if (a->cancelled) return 1;
    if (a->cancel_flag && *a->cancel_flag) return 1;
    return 0;
}

static long long now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static void json_escape_into(const char *in, char *out, size_t outsz) {
    if (!in) in = "";
    size_t j = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && j + 6 < outsz; p++) {
        unsigned char c = *p;
        switch (c) {
        case '"':  out[j++]='\\'; out[j++]='"';  break;
        case '\\': out[j++]='\\'; out[j++]='\\'; break;
        case '\n': out[j++]='\\'; out[j++]='n';  break;
        case '\r': out[j++]='\\'; out[j++]='r';  break;
        case '\t': out[j++]='\\'; out[j++]='t';  break;
        default:
            if (c < 0x20) j += (size_t)snprintf(out + j, outsz - j, "\\u%04x", c);
            else          out[j++] = (char)c;
        }
    }
    out[j] = 0;
}

typedef struct {
    char url[1024];
    char title[512];
    char snippet[1024];
    char perspective[64];
    char provider[32];
    int  provider_rank;
    long long published_at;
    int64_t query_id;
    int64_t memory_link_id;
    double authority;
    int blocked;
    rank_breakdown_t br;
    char host[256];
    char canon[1024];
    int  hostidx;
} row_t;

typedef struct {
    row_t *rows;
    size_t n, cap;
    const char *perspective;
    int64_t query_id;
} collect_t;

static int collect_sink(void *ctx, const search_result_t *r) {
    collect_t *c = ctx;
    if (c->n == c->cap) {
        size_t nc = c->cap ? c->cap * 2 : 16;
        row_t *nr = realloc(c->rows, nc * sizeof *nr);
        if (!nr) return -1;
        c->rows = nr; c->cap = nc;
    }
    row_t *row = &c->rows[c->n++];
    memset(row, 0, sizeof *row);
    snprintf(row->url,     sizeof row->url,     "%s", r->url     ? r->url     : "");
    snprintf(row->title,   sizeof row->title,   "%s", r->title   ? r->title   : "");
    snprintf(row->snippet, sizeof row->snippet, "%s", r->snippet ? r->snippet : "");
    snprintf(row->perspective, sizeof row->perspective, "%s", c->perspective);
    row->provider_rank = r->provider_rank;
    row->published_at  = r->published_at;
    row->query_id      = c->query_id;
    return 0;
}

static void emit(agent_event_fn f, void *ctx, const char *type, const char *payload) {
    agent_event_t e = { type, payload };
    f(ctx, &e);
}

int agent_run(agent_t *a, const agent_request_t *req,
              agent_event_fn emit_fn, void *emit_ctx) {
    a->cancelled = 0;

    LOGI("agent_run: request_id=%s mode=%d text_len=%zu q=%zu rpq=%zu "
         "sec=%zu bytes=%zu mem=%d model=%d provider=%s\n",
         req->request_id, req->mode, req->input_text.len,
         req->max_queries, req->max_results_per_query,
         req->max_seconds, req->max_bytes,
         req->use_memory, req->model_enabled,
         a->provider ? a->provider->name : "(none)");

    if (!a->provider) {
        emit(emit_fn, emit_ctx, "error",
            "{\"status\":\"internal_error\",\"errors\":[{\"component\":\"agent\","
            "\"code\":\"no_provider\",\"message\":\"No search provider configured\","
            "\"retryable\":false}]}");
        return -1;
    }

    if (req->model_enabled) {
        emit(emit_fn, emit_ctx, "error",
            "{\"status\":\"capability_unavailable\",\"errors\":[{\"component\":\"model\","
            "\"code\":\"capability_unavailable\",\"message\":\"Model use not available\","
            "\"retryable\":false}]}");
        return 1;
    }
    /* INVESTIGATE and RESEARCH are implemented below; RANK is the base path. */

    emit(emit_fn, emit_ctx, "started", "{}");

    char text[4096];
    size_t tl = req->input_text.len;
    if (tl >= sizeof text) tl = sizeof text - 1;
    memcpy(text, req->input_text.ptr, tl);
    text[tl] = 0;

    a->turn_seq++;
    int64_t turn_id = 0;
    if (db_insert_turn(a->db, a->turn_seq, "user", text, &turn_id) != 0) {
        emit(emit_fn, emit_ctx, "error",
            "{\"status\":\"internal_error\",\"errors\":[{\"component\":\"db\","
            "\"code\":\"turn_insert_failed\",\"retryable\":false}]}");
        return -1;
    }

    /* --- Shallow deterministic context (M0 §10, unchanged) --- */
    char *planner_input = NULL;
    size_t pi_len = 0;
    if (a->last_user_text && a->last_user_text[0]) {
        size_t pl = strlen(a->last_user_text), cl = strlen(text);
        planner_input = malloc(pl + 1 + cl + 1);
        if (!planner_input) {
            emit(emit_fn, emit_ctx, "error",
                "{\"status\":\"internal_error\",\"errors\":[{\"component\":\"agent\","
                "\"code\":\"alloc_failed\",\"retryable\":false}]}");
            return -1;
        }
        memcpy(planner_input, a->last_user_text, pl);
        planner_input[pl] = ' ';
        memcpy(planner_input + pl + 1, text, cl);
        planner_input[pl + 1 + cl] = 0;
        pi_len = pl + 1 + cl;
        LOGT("agent_run: planner input = '%s'\n", planner_input);
    } else {
        planner_input = strdup(text);
        if (!planner_input) {
            emit(emit_fn, emit_ctx, "error",
                "{\"status\":\"internal_error\",\"errors\":[{\"component\":\"agent\","
                "\"code\":\"alloc_failed\",\"retryable\":false}]}");
            return -1;
        }
        pi_len = strlen(planner_input);
    }

    query_plan_t plan = {0};
    if (query_plan_build(planner_input, pi_len, req->max_queries, &plan) != 0) {
        free(planner_input);
        emit(emit_fn, emit_ctx, "error",
            "{\"status\":\"internal_error\",\"errors\":[{\"component\":\"query\","
            "\"code\":\"plan_failed\",\"message\":\"No usable tokens in input\","
            "\"retryable\":false}]}");
        return -1;
    }
    free(planner_input);
    planner_input = NULL;

    LOGI("query plan: %zu queries\n", plan.count);

    /* --- Optional AI query expansion (subordinate; deterministic first) --- */
    if (model_available() && model_task_policy(text) && plan.count < req->max_queries) {
        char ai[8192];
        if (model_complete(text, ai, sizeof ai) == 0 && ai[0]) {
            char *save = NULL;
            for (char *line = strtok_r(ai, "\n", &save); line && plan.count < req->max_queries; line = strtok_r(NULL, "\n", &save)) {
                while (*line == ' ' || *line == '\t' || *line == '-') line++;
                size_t len = strlen(line);
                while (len && (line[len-1]=='\n'||line[len-1]=='\r'||line[len-1]==' ')) line[--len]=0;
                if (len < 2) continue;
                query_plan_item_t *ni = realloc(plan.items, (plan.count + 1) * sizeof *ni);
                if (!ni) break;
                plan.items = ni;
                plan.items[plan.count].text = strdup(line);
                plan.items[plan.count].perspective = strdup("ai");
                plan.count++;
            }
        }
    }

    /* --- Emit / persist queries --- */
    for (size_t i = 0; i < plan.count; i++) {
        int64_t qid = 0;
        if (db_insert_query(a->db, turn_id, plan.items[i].perspective,
                            plan.items[i].text, &qid) != 0)
            LOGI("agent_run: db_insert_query failed ('%s')\n",
                 plan.items[i].perspective);

        char eq[1024], ep[64], pl[1200];
        json_escape_into(plan.items[i].text,        eq, sizeof eq);
        json_escape_into(plan.items[i].perspective, ep, sizeof ep);
        snprintf(pl, sizeof pl,
                 "{\"perspective\":\"%s\",\"query\":\"%s\"}", ep, eq);
        emit(emit_fn, emit_ctx, "query_planned", pl);

        if (cancelled(a)) {
            emit(emit_fn, emit_ctx, "cancelled", "{\"status\":\"cancelled\"}");
            query_plan_free(&plan);
            return 1;
        }
    }

    /* --- Dispatch --- */
    long long t0 = now_ms();
    size_t bytes_used = 0;
    size_t failed_queries = 0;
    int budget_exhausted = 0;

    collect_t *blocks = NULL;
    size_t nblocks = 0, cap_blocks = 0;

    for (size_t i = 0; i < plan.count; i++) {
        if (cancelled(a)) break;

        long rem_ms = 0;
        if (req->max_seconds > 0) {
            long long elapsed = now_ms() - t0;
            long long budget  = (long long)req->max_seconds * 1000LL;
            if (elapsed >= budget) { budget_exhausted = 1; break; }
            rem_ms = (long)(budget - elapsed);
        }

        size_t rem_bytes = 0;
        if (req->max_bytes > 0) {
            if (bytes_used >= req->max_bytes) { budget_exhausted = 1; break; }
            rem_bytes = req->max_bytes - bytes_used;
        } else {
            rem_bytes = 4u * 1024u * 1024u;   /* safety default */
        }

        char eq[1024], ep[64], pl[1200];
        json_escape_into(plan.items[i].text,        eq, sizeof eq);
        json_escape_into(plan.items[i].perspective, ep, sizeof ep);
        snprintf(pl, sizeof pl,
                 "{\"perspective\":\"%s\",\"query\":\"%s\"}", ep, eq);
        emit(emit_fn, emit_ctx, "search_started", pl);

        int64_t qid = 0;
        db_find_query(a->db, turn_id, plan.items[i].perspective, &qid);

        collect_t c; memset(&c, 0, sizeof c);
        c.perspective = plan.items[i].perspective;
        c.query_id = qid;

        search_request_t sreq;
        memset(&sreq, 0, sizeof sreq);
        sreq.text = plan.items[i].text;
        sreq.perspective = plan.items[i].perspective;
        sreq.max_results = req->max_results_per_query;
        sreq.timeout_ms = rem_ms;
        sreq.max_response_bytes = rem_bytes;
        sreq.cancel = (const volatile int *)a->cancel_flag;
        sreq.include_hosts = req->include_hosts;
        sreq.include_hosts_count = req->include_hosts_count;
        sreq.exclude_hosts = req->exclude_hosts;
        sreq.exclude_hosts_count = req->exclude_hosts_count;
        int rc = a->provider->execute(a->provider, &sreq, collect_sink, &c);
        bytes_used += a->provider->last_response_bytes;

        if (rc != 0) {
            failed_queries++;
            const char *ec  = a->provider->err_component ? a->provider->err_component : "search";
            const char *code= a->provider->err_code      ? a->provider->err_code      : "provider_failed";
            const char *msg = a->provider->err_message   ? a->provider->err_message   : "provider failed";
            int retry       = a->provider->err_retryable;

            char em[512]; json_escape_into(msg, em, sizeof em);
            char epayload[2048];
            snprintf(epayload, sizeof epayload,
                "{\"status\":\"search_failed\",\"perspective\":\"%s\",\"query\":\"%s\","
                "\"errors\":[{\"component\":\"%s\",\"code\":\"%s\","
                "\"message\":\"%s\",\"retryable\":%s}]}",
                ep, eq, ec, code, em, retry ? "true" : "false");
            emit(emit_fn, emit_ctx, "error", epayload);
            LOGI("provider '%s' failed for '%s': %s (%s)\n",
                 a->provider->name, plan.items[i].perspective, code, msg);
        }

        char done[256];
        snprintf(done, sizeof done,
                 "{\"perspective\":\"%s\",\"results\":%zu}", ep, c.n);
        emit(emit_fn, emit_ctx, "search_completed", done);

        if (nblocks == cap_blocks) {
            size_t nc = cap_blocks ? cap_blocks * 2 : 8;
            collect_t *nb = realloc(blocks, nc * sizeof *nb);
            if (!nb) { free(c.rows); continue; }
            blocks = nb; cap_blocks = nc;
        }
        blocks[nblocks++] = c;
    }

    /* --- Rank (pass 1) --- */
    char seen_url[128][1024]; size_t nseen = 0;
    for (size_t bi = 0; bi < nblocks; bi++) {
        collect_t *c = &blocks[bi];
        for (size_t r = 0; r < c->n; r++) {
            if (cancelled(a)) break;
            row_t *row = &c->rows[r];
            if (url_canonicalize(row->url, row->canon, sizeof row->canon) != 0)
                snprintf(row->canon, sizeof row->canon, "%s", row->url);

            int64_t link_id = 0;
            double authority = 0.0;
            int blocked = 0;
            if (db_lookup_link(a->db, row->canon, &link_id) == 0)
                row->memory_link_id = link_id;
            if (db_lookup_authority(a->db, row->canon, &authority, &blocked) == 0)
                row->authority = authority;
            row->blocked = blocked;

            double novelty = 1.0;
            for (size_t s = 0; s < nseen; s++)
                if (strcmp(seen_url[s], row->canon) == 0) { novelty = 0.5; break; }
            if (nseen < 128)
                snprintf(seen_url[nseen++], sizeof seen_url[0], "%s", row->canon);

            rank_result_ex(plan.items[bi].text, row->title, row->snippet,
                           row->authority, novelty, &row->br);

            const char *h = strstr(row->canon, "://");
            row->host[0] = 0;
            if (h) {
                h += 3;
                const char *slash = strchr(h, '/');
                size_t hl = slash ? (size_t)(slash - h) : strlen(h);
                if (hl >= sizeof row->host) hl = sizeof row->host - 1;
                memcpy(row->host, h, hl);
                row->host[hl] = 0;
            }
        }
    }

    /* --- Multi-source budget (pass 2: group by host) --- */
    size_t src_cap = req->source_count ? req->source_count : 1024;
    if (src_cap > 128) src_cap = 128;
    char host_names[128][256];
    double host_max[128];
    int host_n = 0;
    for (int s = 0; s < 128; s++) host_max[s] = 0.0;
    for (size_t bi = 0; bi < nblocks; bi++)
        for (size_t r = 0; r < blocks[bi].n; r++) {
            row_t *row = &blocks[bi].rows[r];
            int found = -1;
            for (int s = 0; s < host_n; s++)
                if (strcmp(host_names[s], row->host) == 0) { found = s; break; }
            if (found < 0 && host_n < 128) {
                snprintf(host_names[host_n], 256, "%s", row->host);
                found = host_n++;
            }
            row->hostidx = found;
            if (found >= 0 && row->br.rank_score > host_max[found])
                host_max[found] = row->br.rank_score;
        }
    int host_order[128];
    for (int s = 0; s < host_n; s++) host_order[s] = s;
    for (int i = 0; i < host_n; i++)
        for (int j = i + 1; j < host_n; j++)
            if (host_max[host_order[j]] > host_max[host_order[i]]) {
                int t = host_order[i]; host_order[i] = host_order[j]; host_order[j] = t;
            }
    int selected_hosts = host_n < (int)src_cap ? host_n : (int)src_cap;

    row_t *sel[1024]; int nsel = 0;
    size_t per = req->max_results_per_query ? req->max_results_per_query : 10;
    for (int s = 0; s < selected_hosts; s++) {
        int hidx = host_order[s];
        row_t *hrows[1024]; int nh = 0;
        for (size_t bi = 0; bi < nblocks; bi++)
            for (size_t r = 0; r < blocks[bi].n; r++) {
                row_t *row = &blocks[bi].rows[r];
                if (row->hostidx == hidx && nh < 1024) hrows[nh++] = row;
            }
        for (int i = 0; i < nh; i++)
            for (int j = i + 1; j < nh; j++)
                if (hrows[j]->br.rank_score > hrows[i]->br.rank_score) {
                    row_t *t = hrows[i]; hrows[i] = hrows[j]; hrows[j] = t;
                }
        for (int i = 0; i < nh && (size_t)i < per && nsel < 1024; i++)
            sel[nsel++] = hrows[i];
    }
    for (int i = 0; i < nsel; i++)
        for (int j = i + 1; j < nsel; j++)
            if (sel[j]->br.rank_score > sel[i]->br.rank_score) {
                row_t *t = sel[i]; sel[i] = sel[j]; sel[j] = t;
            }
    int w = 0;
    for (int i = 0; i < nsel; i++) {
        int dup = 0;
        for (int k = 0; k < w; k++)
            if (strcmp(sel[k]->canon, sel[i]->canon) == 0) { dup = 1; break; }
        if (!dup) sel[w++] = sel[i];
    }
    nsel = w;

    for (int s = 0; s < selected_hosts; s++) {
        int hidx = host_order[s];
        char sp[1024];
        snprintf(sp, sizeof sp,
            "{\"host\":\"%s\",\"relevance\":%.4f,\"scraped\":true}",
            host_names[hidx], host_max[hidx]);
        emit(emit_fn, emit_ctx, "source_ranked", sp);
    }

    /* --- Persist + emit (pass 3) --- */
    size_t total = 0, sources = 0;
    for (int i = 0; i < nsel; i++) {
        row_t *row = sel[i];
        if (db_insert_search_result(a->db, row->query_id, a->provider->name,
                                    row->provider_rank, row->memory_link_id,
                                    row->canon, row->title, row->snippet,
                                    row->published_at, row->br.rank_score, NULL) != 0)
            LOGI("agent_run: db_insert_search_result failed url=%s\n", row->canon);

        total++;
        if (!row->blocked) sources++;

        char eu[1200], et[1024], ep[64];
        json_escape_into(row->canon,       eu, sizeof eu);
        json_escape_into(row->title,       et, sizeof et);
        json_escape_into(row->perspective, ep, sizeof ep);

        char pl[3072];
        snprintf(pl, sizeof pl,
            "{\"url\":\"%s\",\"title\":\"%s\",\"perspective\":\"%s\","
            "\"lexical_fit\":%.4f,\"phrase_fit\":%.4f,"
            "\"authority\":%.4f,\"novelty\":%.4f,\"rank_score\":%.4f}",
            eu, et, ep,
            row->br.lexical_fit, row->br.phrase_fit,
            row->br.authority, row->br.novelty, row->br.rank_score);
        emit(emit_fn, emit_ctx, "result_ranked", pl);
    }

    /* M4: INVESTIGATE — fetch top-ranked pages, extract passages, gate evidence. */
    const char *investigate_status = NULL;
    if (req->mode == MS_MODE_INVESTIGATE) {
        int total_passages = 0, groups = 0, scenarios = 0;
        char seen_hosts[32][256]; int nhosts = 0;
        long timeout = req->max_seconds > 0 ? (long)req->max_seconds * 1000 : 15000;
        size_t maxb = req->max_bytes > 0 ? req->max_bytes : 4u * 1024u * 1024u;
        int fetched = 0;
        for (size_t bi = 0; bi < nblocks && fetched < 8; bi++) {
            collect_t *c = &blocks[bi];
            for (size_t r = 0; r < c->n && fetched < 8; r++) {
                if (cancelled(a)) break;
                const char *u = c->rows[r].url;
                if (!u || !u[0]) continue;
                fetch_result_t fr; char ferr[128] = {0};
                if (fetch_url(u, &fr, timeout, maxb, a->cancel_flag, ferr, sizeof ferr) != 0) {
                    if (cancelled(a)) break;
                    continue;
                }
                fetched++;
                extract_result_t er;
                if (extract_content(fr.content_type, fr.body, fr.body_len, &er) != 0) {
                    fetch_result_free(&fr); continue;
                }
                /* host for group counting */
                char host[256] = {0};
                const char *h = strstr(fr.final_url, "://");
                if (h) { h += 3; const char *slash = strchr(h, '/'); size_t hl = slash ? (size_t)(slash - h) : strlen(h); if (hl >= sizeof host) hl = sizeof host - 1; memcpy(host, h, hl); host[hl] = 0; }
                int newhost = 1;
                for (int s = 0; s < nhosts; s++) if (strcmp(seen_hosts[s], host) == 0) { newhost = 0; break; }
                if (newhost && nhosts < 32) { snprintf(seen_hosts[nhosts++], 256, "%s", host); groups++; scenarios++; }
                total_passages += (int)er.passage_count;
                char ev[256];
                snprintf(ev, sizeof ev, "{\"url\":\"%s\",\"passages\":%zu}", fr.final_url, er.passage_count);
                emit(emit_fn, emit_ctx, "page_fetched", ev);
                emit(emit_fn, emit_ctx, "page_extracted", ev);
                extract_result_free(&er);
                fetch_result_free(&fr);
            }
        }
        int sufficient = evidence_gate(total_passages, groups, scenarios);
        char evc[512];
        snprintf(evc, sizeof evc,
            "{\"passages\":%d,\"groups\":%d,\"scenarios\":%d,\"sufficient\":%s}",
            total_passages, groups, scenarios, sufficient ? "true" : "false");
        emit(emit_fn, emit_ctx, "evidence_updated", evc);
        investigate_status = sufficient ? "answered" : "insufficient_evidence";
    }

    /* M4: compute research metrics (claims, groups, scenarios) from ranked rows. */
    char rclaims[64][17]; size_t nrclaims = 0;
    char rhosts[64][256]; size_t nrhosts = 0;
    for (size_t bi = 0; bi < nblocks; bi++) {
        collect_t *c = &blocks[bi];
        for (size_t r = 0; r < c->n; r++) {
            const char *fp_src = c->rows[r].title[0] ? c->rows[r].title : c->rows[r].url;
            char fp[17]; claim_fingerprint(fp_src, fp);
            int dup = 0;
            for (size_t s = 0; s < nrclaims; s++) if (strcmp(rclaims[s], fp) == 0) { dup = 1; break; }
            if (!dup && nrclaims < 64) snprintf(rclaims[nrclaims++], 17, "%s", fp);
            const char *u = c->rows[r].url;
            const char *h = u ? strstr(u, "://") : NULL;
            char host[256] = {0};
            if (h) { h += 3; const char *slash = strchr(h, '/'); size_t hl = slash ? (size_t)(slash - h) : strlen(h); if (hl >= sizeof host) hl = sizeof host - 1; memcpy(host, h, hl); host[hl] = 0; }
            int hdup = 0;
            for (size_t s = 0; s < nrhosts; s++) if (strcmp(rhosts[s], host) == 0) { hdup = 1; break; }
            if (!hdup && nrhosts < 64) snprintf(rhosts[nrhosts++], 256, "%s", host);
        }
    }

    for (size_t bi = 0; bi < nblocks; bi++) free(blocks[bi].rows);
    free(blocks);

    /* M4: research relevance (claim clusters + evidence gate). */
    const char *final_status = NULL;
    if (req->mode == MS_MODE_RESEARCH) {
        int group_count = (int)nrhosts;
        int scenario_count = (int)nrhosts; /* provisional: host == scenario */
        int sufficient = evidence_gate((int)total, group_count, scenario_count);
        char cs[512];
        snprintf(cs, sizeof cs,
            "{\"claims\":%zu,\"passages\":%d,\"groups\":%d,\"scenarios\":%d,"
            "\"sufficient\":%s}",
            nrclaims, (int)total, group_count, scenario_count,
            sufficient ? "true" : "false");
        emit(emit_fn, emit_ctx, "claim_scored", cs);
        final_status = sufficient ? "answered" : "insufficient_evidence";
    }

    const char *status;
    if (cancelled(a))         status = "cancelled";
    else if (budget_exhausted) status = "budget_exhausted";
    else if (failed_queries)   status = "search_failed";
    else if (investigate_status) status = investigate_status;
    else if (final_status)     status = final_status;
    else                       status = "ranked";

    const char *mode_str = req->mode == MS_MODE_INVESTIGATE ? "investigate"
                         : req->mode == MS_MODE_RESEARCH ? "research" : "rank";
    char fin[640];
    snprintf(fin, sizeof fin,
        "{\"status\":\"%s\",\"mode\":\"%s\",\"queries\":%zu,"
        "\"results\":%zu,\"sources\":%zu,\"answer\":null,"
        "\"failed_queries\":%zu,\"bytes_used\":%zu,"
        "\"memory\":{\"available\":%s,\"mode\":\"%s\"},"
        "\"provider\":\"%s\"}",
        status, mode_str, plan.count, total, sources,
        failed_queries, bytes_used,
        db_memory_attached(a->db) ? "true" : "false",
        db_memory_attached(a->db) ? "readonly" : "unavailable",
        a->provider->name);

    LOGI("agent_run: done status=%s queries=%zu results=%zu sources=%zu bytes=%zu\n",
         status, plan.count, total, sources, bytes_used);

    emit(emit_fn, emit_ctx, cancelled(a) ? "cancelled" : "completed", fin);

    free(a->last_user_text);
    a->last_user_text = strdup(text);

    query_plan_free(&plan);
    return 0;
}