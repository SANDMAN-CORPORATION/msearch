#define _GNU_SOURCE
#include "agent_cap.h"
#include "db.h"
#include "search_provider.h"
#include "fetch.h"
#include "crawl.h"
#include "evidence.h"
#include "export.h"
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MSEARCH_CAP_PROTOCOL_VERSION "1.0"
#define MSEARCH_CAP_SCHEMA_VERSION "1"

const char *agent_cap_op_name(ms_cap_op_t op) {
    switch (op) {
        case MS_CAP_SEARCH: return "search";
        case MS_CAP_INVESTIGATE: return "investigate";
        case MS_CAP_RESEARCH: return "research";
        case MS_CAP_FETCH: return "fetch";
        case MS_CAP_CRAWL: return "crawl";
        case MS_CAP_JOB_STATUS: return "job_status";
        case MS_CAP_JOB_CANCEL: return "job_cancel";
        case MS_CAP_JOB_RESUME: return "job_resume";
        case MS_CAP_JOB_RESULT: return "job_result";
        case MS_CAP_RETRIEVAL: return "retrieval";
        case MS_CAP_EVIDENCE: return "evidence";
        case MS_CAP_EXPLANATION: return "explanation";
        case MS_CAP_EXPORT: return "export";
    }
    return "unknown";
}

static void json_escape(const char *in, char *out, size_t cap) {
    if (!in) in = "";
    size_t j = 0;
    for (const unsigned char *p = (const unsigned char *)in; *p && j + 6 < cap; p++) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') { if (j + 2 < cap) { out[j++] = '\\'; out[j++] = (char)c; } }
        else if (c == '\n') { out[j++] = '\\'; out[j++] = 'n'; }
        else if (c == '\r') { out[j++] = '\\'; out[j++] = 'r'; }
        else if (c == '\t') { out[j++] = '\\'; out[j++] = 't'; }
        else if (c < 0x20) { j += (size_t)snprintf(out + j, cap - j, "\\u%04x", c); }
        else out[j++] = (char)c;
    }
    out[j] = 0;
}

static void input_str(const agent_cap_request_t *req, char *out, size_t cap) {
    size_t l = req->input.len;
    if (l >= cap) l = cap - 1;
    memcpy(out, req->input.ptr ? req->input.ptr : "", l);
    out[l] = 0;
}

static void emit_ev(agent_cap_event_fn emit, void *ctx, const char *id,
                    const char *type, const char *payload) {
    agent_cap_event_t e;
    snprintf(e.id, sizeof e.id, "%s", id);
    e.type = type;
    e.payload_json = payload;
    emit(ctx, &e);
}

static int cap_error(agent_cap_event_fn emit, void *ctx, const char *id,
                     const char *code, const char *msg) {
    char p[1024], ec[128], em[512];
    json_escape(code, ec, sizeof ec);
    json_escape(msg, em, sizeof em);
    snprintf(p, sizeof p,
        "{\"status\":\"error\",\"errors\":[{\"component\":\"capability\",\"code\":\"%s\","
        "\"message\":\"%s\",\"retryable\":false}]}", ec, em);
    emit_ev(emit, ctx, id, "error", p);
    return -1;
}

typedef struct { agent_cap_event_fn cap; void *ctx; char id[80]; } bridge_t;

static int bridge_fn(void *vctx, const agent_event_t *ev) {
    bridge_t *b = vctx;
    agent_cap_event_t ce;
    snprintf(ce.id, sizeof ce.id, "%s", b->id);
    ce.type = ev->type;
    ce.payload_json = ev->payload_json;
    return b->cap(b->ctx, &ce);
}

typedef struct { agent_cap_event_fn cap; void *ctx; char id[80]; } rsink_t;

static int rsink(void *v, const search_result_t *r) {
    rsink_t *s = v;
    char p[2048], u[1024], t[512], sn[1024];
    json_escape(r->url ? r->url : "", u, sizeof u);
    json_escape(r->title ? r->title : "", t, sizeof t);
    json_escape(r->snippet ? r->snippet : "", sn, sizeof sn);
    snprintf(p, sizeof p,
        "{\"url\":\"%s\",\"title\":\"%s\",\"snippet\":\"%s\",\"provider_rank\":%d,"
        "\"published_at\":%lld}", u, t, sn, r->provider_rank, (long long)r->published_at);
    emit_ev(s->cap, s->ctx, s->id, "retrieval_result", p);
    return 0;
}

static int run_agent_mode(agent_t *a, const agent_cap_request_t *req, ms_mode_t mode,
                          agent_cap_event_fn emit, void *ctx, const char *id) {
    agent_request_t ar;
    memset(&ar, 0, sizeof ar);
    ar.request_id = req->request_id;
    ar.mode = mode;
    ar.input_text = req->input;
    ar.max_queries = req->max_queries ? req->max_queries : 4; /* 0 = unset */
    ar.max_results_per_query = req->max_results;
    ar.max_seconds = req->max_seconds;
    ar.max_bytes = req->max_bytes;
    ar.include_hosts = req->include_hosts; ar.include_hosts_count = req->include_hosts_count;
    ar.exclude_hosts = req->exclude_hosts; ar.exclude_hosts_count = req->exclude_hosts_count;
    ar.use_memory = 1;
    if (req->cancel) agent_set_cancel_flag(a, req->cancel);
    bridge_t b = { emit, ctx, {0} };
    snprintf(b.id, sizeof b.id, "%s", id);
    int rc = agent_run(a, &ar, bridge_fn, &b);
    emit_ev(emit, ctx, id, "cap_completed", "{\"protocol_version\":\"" MSEARCH_CAP_PROTOCOL_VERSION "\"}");
    return rc;
}

int agent_cap_invoke(agent_t *a, const agent_cap_request_t *req,
                     agent_cap_event_fn emit, void *ctx) {
    if (!a || !req || !emit) return -1;
    char id[80];
    snprintf(id, sizeof id, "%s:%s",
             req->request_id[0] ? req->request_id : "cap", agent_cap_op_name(req->op));
    emit_ev(emit, ctx, id, "cap_started",
            "{\"protocol_version\":\"" MSEARCH_CAP_PROTOCOL_VERSION "\"}");

    ms_db_t *db = agent_db(a);
    char buf[2048];

    switch (req->op) {
        case MS_CAP_SEARCH:
            return run_agent_mode(a, req, MS_MODE_RANK, emit, ctx, id);
        case MS_CAP_INVESTIGATE:
            return run_agent_mode(a, req, MS_MODE_INVESTIGATE, emit, ctx, id);
        case MS_CAP_RESEARCH:
            return run_agent_mode(a, req, MS_MODE_RESEARCH, emit, ctx, id);
        case MS_CAP_EXPLANATION: {
            input_str(req, buf, sizeof buf);
            char q[512]; json_escape(buf, q, sizeof q);
            snprintf(buf, sizeof buf,
                "{\"query\":\"%s\",\"protocol_version\":\"" MSEARCH_CAP_PROTOCOL_VERSION "\","
                "\"schema_version\":\"" MSEARCH_CAP_SCHEMA_VERSION "\","
                "\"ranking_factors\":[\"bm25\",\"source_diversity\","
                "\"host_filter\",\"collection_scope\",\"boilerplate_penalty\"],"
                "\"filters\":{\"include_hosts\":%zu,\"exclude_hosts\":%zu},"
                "\"evidence_links\":[],"
                "\"note\":\"deterministic ranking; no LLM involvement\"}",
                q, req->include_hosts_count, req->exclude_hosts_count);
            emit_ev(emit, ctx, id, "explanation_result", buf);
            emit_ev(emit, ctx, id, "cap_completed", "{\"protocol_version\":\"" MSEARCH_CAP_PROTOCOL_VERSION "\",\"schema_version\":\"" MSEARCH_CAP_SCHEMA_VERSION "\"}");
            return 0;
        }

        case MS_CAP_RETRIEVAL: {
            search_provider_t *p = agent_provider(a);
            if (!p) return cap_error(emit, ctx, id, "no_provider", "no search provider");
            input_str(req, buf, sizeof buf);
            search_request_t sr;
            memset(&sr, 0, sizeof sr);
            sr.text = buf;
            sr.max_results = req->max_results;
            sr.timeout_ms = req->max_seconds > 0 ? (long)req->max_seconds * 1000 : 15000;
            sr.max_response_bytes = req->max_bytes;
            sr.cancel = req->cancel;
            sr.include_hosts = req->include_hosts; sr.include_hosts_count = req->include_hosts_count;
            sr.exclude_hosts = req->exclude_hosts; sr.exclude_hosts_count = req->exclude_hosts_count;
            rsink_t rs = { emit, ctx, {0} };
            snprintf(rs.id, sizeof rs.id, "%s", id);
            int rc = p->execute(p, &sr, rsink, &rs);
            emit_ev(emit, ctx, id, "cap_completed", "{\"protocol_version\":\"" MSEARCH_CAP_PROTOCOL_VERSION "\"}");
            return rc;
        }

        case MS_CAP_FETCH: {
            input_str(req, buf, sizeof buf);
            fetch_result_t fr;
            char e[256] = {0};
            int rc = fetch_url(buf, &fr, req->max_seconds > 0 ? (long)req->max_seconds * 1000 : 15000,
                               req->max_bytes, req->cancel, e, sizeof e);
            if (rc != 0) return cap_error(emit, ctx, id, "fetch_failed", e);
            char u[1024], ct[128], hash[32], textbuf[4096];
            textbuf[0] = 0;
            json_escape(fr.final_url ? fr.final_url : "", u, sizeof u);
            json_escape(fr.content_type ? fr.content_type : "", ct, sizeof ct);
            json_escape(fr.content_hash ? fr.content_hash : "", hash, sizeof hash);
            if (fr.content_type && strncmp(fr.content_type, "text/", 5) == 0 &&
                fr.body_len < sizeof textbuf) {
                char esc[4096];
                json_escape(fr.body ? (const char *)fr.body : "", esc, sizeof esc);
                snprintf(textbuf, sizeof textbuf, ",\"text\":\"%s\"", esc);
            }
            snprintf(buf, sizeof buf,
                "{\"url\":\"%s\",\"status\":%ld,\"content_type\":\"%s\",\"bytes\":%zu,"
                "\"content_hash\":\"%s\"%s}",
                u, (long)fr.status_code, ct, (size_t)fr.body_len, hash, textbuf);
            emit_ev(emit, ctx, id, "fetch_result", buf);
            fetch_result_free(&fr);
            emit_ev(emit, ctx, id, "cap_completed", "{\"protocol_version\":\"" MSEARCH_CAP_PROTOCOL_VERSION "\"}");
            return 0;
        }

        case MS_CAP_CRAWL: {
            input_str(req, buf, sizeof buf);
            /* Idempotency: reuse existing job for the same input URL. */
            sqlite3 *h = db_handle(db);
            sqlite3_stmt *lk = NULL;
            char existing_job[128] = {0};
            if (sqlite3_prepare_v2(h, "SELECT job_id FROM job WHERE input=? AND operation='crawl' LIMIT 1",
                                   -1, &lk, NULL) == SQLITE_OK) {
                sqlite3_bind_text(lk, 1, buf, -1, SQLITE_STATIC);
                if (sqlite3_step(lk) == SQLITE_ROW) {
                    const char *jid = (const char *)sqlite3_column_text(lk, 0);
                    if (jid) snprintf(existing_job, sizeof existing_job, "%s", jid);
                }
                sqlite3_finalize(lk);
            }
            if (existing_job[0]) {
                char cbuf[256];
                snprintf(cbuf, sizeof cbuf, "{\"job_id\":\"%s\",\"rc\":0,\"idempotent\":true,\"protocol_version\":\"%s\"}", existing_job, MSEARCH_CAP_PROTOCOL_VERSION);
                emit_ev(emit, ctx, id, "cap_completed", cbuf);
                return 0;
            }
            /* Persist a durable job row. */
            sqlite3_stmt *js = NULL;
            long long job_row = 0;
            if (sqlite3_prepare_v2(h,
                "INSERT INTO job(job_id,operation,input,status,owner,created_at,updated_at) "
                "VALUES(?,?,?,?,?,?,?)", -1, &js, NULL) == SQLITE_OK) {
                sqlite3_bind_text(js, 1, id, -1, SQLITE_STATIC);
                sqlite3_bind_text(js, 2, "crawl", -1, SQLITE_STATIC);
                sqlite3_bind_text(js, 3, buf, -1, SQLITE_STATIC);
                sqlite3_bind_text(js, 4, "running", -1, SQLITE_STATIC);
                sqlite3_bind_text(js, 5, "agent", -1, SQLITE_STATIC);
                sqlite3_bind_int64(js, 6, (long long)time(NULL));
                sqlite3_bind_int64(js, 7, (long long)time(NULL));
                if (sqlite3_step(js) == SQLITE_DONE) job_row = sqlite3_last_insert_rowid(h);
                sqlite3_finalize(js);
            }
            crawl_cfg_t cfg;
            memset(&cfg, 0, sizeof cfg);
            cfg.max_depth = 4;
            cfg.max_pages = req->max_results > 0 ? (int)req->max_results : 500;
            cfg.workers = 1;
            cfg.delay_ms = 1000;
            cfg.scope = "host";
            cfg.max_bytes = req->max_bytes;
            cfg.max_seconds = (int)req->max_seconds;
            int rc = crawl_site_ex(buf, &cfg, NULL, NULL, req->cancel);
            /* Update job status. */
            if (job_row > 0) {
                sqlite3_stmt *us = NULL;
                if (sqlite3_prepare_v2(h,
                    "UPDATE job SET status=?,updated_at=?,result=? WHERE id=?",
                    -1, &us, NULL) == SQLITE_OK) {
                    sqlite3_bind_text(us, 1, rc == 0 ? "completed" : "failed", -1, SQLITE_STATIC);
                    sqlite3_bind_int64(us, 2, (long long)time(NULL));
                    sqlite3_bind_text(us, 3, rc == 0 ? "{\"ok\":true}" : "{\"ok\":false}", -1, SQLITE_STATIC);
                    sqlite3_bind_int64(us, 4, job_row);
                    sqlite3_step(us); sqlite3_finalize(us);
                }
            }
            char cbuf[256];
            snprintf(cbuf, sizeof cbuf, "{\"job_id\":\"%s\",\"rc\":%d,\"protocol_version\":\"%s\"}", id, rc, MSEARCH_CAP_PROTOCOL_VERSION);
            emit_ev(emit, ctx, id, "cap_completed", cbuf);
            return rc;
        }

        case MS_CAP_JOB_STATUS: {
            input_str(req, buf, sizeof buf);
            sqlite3 *h = db_handle(db);
            /* If a job_id is supplied, report that job's status. */
            if (buf[0]) {
                sqlite3_stmt *st = NULL;
                char jstatus[64] = "unknown", jresult[512] = "";
                if (sqlite3_prepare_v2(h,
                    "SELECT status,result FROM job WHERE job_id=?",
                    -1, &st, NULL) == SQLITE_OK) {
                    sqlite3_bind_text(st, 1, buf, -1, SQLITE_STATIC);
                    if (sqlite3_step(st) == SQLITE_ROW) {
                        const char *s = (const char *)sqlite3_column_text(st, 0);
                        const char *r = (const char *)sqlite3_column_text(st, 1);
                        if (s) snprintf(jstatus, sizeof jstatus, "%s", s);
                        if (r) snprintf(jresult, sizeof jresult, "%s", r);
                    }
                    sqlite3_finalize(st);
                }
                char out[768];
                snprintf(out, sizeof out, "{\"job_id\":\"%s\",\"status\":\"%s\",\"result\":%s}",
                    buf, jstatus, jresult[0] ? jresult : "null");
                emit_ev(emit, ctx, id, "job_status", out);
                emit_ev(emit, ctx, id, "cap_completed", "{\"protocol_version\":\"" MSEARCH_CAP_PROTOCOL_VERSION "\"}");
                return 0;
            }
            long p0 = frontier_count_state(db, 0), a = frontier_count_state(db, 1);
            long d = frontier_count_state(db, 2), f = frontier_count_state(db, 3);
            long sk = frontier_count_state(db, 4);
            sqlite3_stmt *st = NULL;
            long workers = 0;
            if (sqlite3_prepare_v2(h,
                "SELECT COUNT(DISTINCT owner) FROM frontier WHERE state=1 AND owner IS NOT NULL",
                -1, &st, NULL) == SQLITE_OK) {
                if (sqlite3_step(st) == SQLITE_ROW) workers = sqlite3_column_int64(st, 0);
                sqlite3_finalize(st);
            }
            snprintf(buf, sizeof buf,
                "{\"pending\":%ld,\"active\":%ld,\"done\":%ld,\"failed\":%ld,\"skipped\":%ld,"
                "\"workers\":%ld}", p0, a, d, f, sk, workers);
            emit_ev(emit, ctx, id, "job_status", buf);
            emit_ev(emit, ctx, id, "cap_completed", "{\"protocol_version\":\"" MSEARCH_CAP_PROTOCOL_VERSION "\"}");
            return 0;
        }

        case MS_CAP_JOB_CANCEL:
        case MS_CAP_JOB_RESUME:
        case MS_CAP_JOB_RESULT: {
            input_str(req, buf, sizeof buf);
            sqlite3 *h = db_handle(db);
            sqlite3_stmt *st = NULL;
            const char *new_status = (req->op == MS_CAP_JOB_CANCEL) ? "cancelled" :
                                     (req->op == MS_CAP_JOB_RESUME) ? "running" : NULL;
            if (new_status) {
                if (sqlite3_prepare_v2(h, "UPDATE job SET status=?,updated_at=? WHERE job_id=?",
                                       -1, &st, NULL) == SQLITE_OK) {
                    sqlite3_bind_text(st, 1, new_status, -1, SQLITE_STATIC);
                    sqlite3_bind_int64(st, 2, (long long)time(NULL));
                    sqlite3_bind_text(st, 3, buf, -1, SQLITE_STATIC);
                    sqlite3_step(st); sqlite3_finalize(st);
                }
            }
            /* get_result: fetch stored result. */
            if (req->op == MS_CAP_JOB_RESULT) {
                char res[1024] = "null";
                sqlite3_stmt *r = NULL;
                if (sqlite3_prepare_v2(h, "SELECT result FROM job WHERE job_id=?",
                                       -1, &r, NULL) == SQLITE_OK) {
                    sqlite3_bind_text(r, 1, buf, -1, SQLITE_STATIC);
                    if (sqlite3_step(r) == SQLITE_ROW) {
                        const char *rr = (const char *)sqlite3_column_text(r, 0);
                        if (rr) snprintf(res, sizeof res, "%s", rr);
                    }
                    sqlite3_finalize(r);
                }
                char out[1280];
                snprintf(out, sizeof out, "{\"job_id\":\"%s\",\"result\":%s}", buf, res);
                emit_ev(emit, ctx, id, "job_result", out);
            } else {
                char out[256];
                snprintf(out, sizeof out, "{\"job_id\":\"%s\",\"status\":\"%s\"}",
                         buf, new_status ? new_status : "ok");
                emit_ev(emit, ctx, id, "job_status", out);
            }
            emit_ev(emit, ctx, id, "cap_completed",
                    "{\"protocol_version\":\"" MSEARCH_CAP_PROTOCOL_VERSION "\"}");
            return 0;
        }

        case MS_CAP_EVIDENCE: {
            input_str(req, buf, sizeof buf);
            evidence_result_t ev;
            int rc = evidence_evaluate(db_handle(db), buf, NULL, 0, &ev);
            if (rc != 0) return cap_error(emit, ctx, id, "evidence_failed", "evaluate failed");
            snprintf(buf, sizeof buf,
                "{\"support\":%d,\"contradict\":%d,\"independent_groups\":%d,"
                "\"sufficient\":%s,\"contradictory\":%s}",
                ev.n_support, ev.n_contradict, ev.independent_groups,
                ev.sufficient ? "true" : "false", ev.contradictory ? "true" : "false");
            emit_ev(emit, ctx, id, "evidence_result", buf);
            emit_ev(emit, ctx, id, "cap_completed", "{\"protocol_version\":\"" MSEARCH_CAP_PROTOCOL_VERSION "\"}");
            return 0;
        }

        case MS_CAP_EXPORT: {
            sqlite3 *h = db_handle(db);
            const char *file = req->file ? req->file : "";
            /* Export sandbox: reject traversal, absolute paths, and empty paths. */
            if (!file[0] || strstr(file, "..") || file[0] == '/' || file[0] == '\\' ||
                (strlen(file) > 1 && file[1] == ':')) {
                return cap_error(emit, ctx, id, "invalid_path",
                                 "export path must be relative, non-empty, and must not contain '..' or drive/absolute prefixes");
            }
            const char *fmt = req->format ? req->format : "csv";
            int rc;
            if (strcmp(fmt, "md") == 0) rc = export_md_col(h, file, NULL);
            else if (strcmp(fmt, "bib") == 0) rc = export_bib_col(h, file, NULL);
            else if (strcmp(fmt, "graph") == 0) rc = export_graph(h, file);
            else rc = export_csv_col(h, file, NULL);
            if (rc != 0) return cap_error(emit, ctx, id, "export_failed", "export failed");
            char f[1024];
            json_escape(file, f, sizeof f);
            snprintf(buf, sizeof buf, "{\"file\":\"%s\",\"format\":\"%s\"}", f, fmt);
            emit_ev(emit, ctx, id, "export_result", buf);
            emit_ev(emit, ctx, id, "cap_completed", "{\"protocol_version\":\"" MSEARCH_CAP_PROTOCOL_VERSION "\"}");
            return 0;
        }
    }
    return cap_error(emit, ctx, id, "unknown_op", "unknown capability op");
}