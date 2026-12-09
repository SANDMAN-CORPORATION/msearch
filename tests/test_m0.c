#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "query.h"
#include "rank.h"
#include "protocol.h"

static int fails = 0;
#define CK(cond, msg) do { if (!(cond)) { \
    fprintf(stderr, "FAIL: %s\n", msg); fails++; } } while (0)

static void test_query_determinism(void) {
    const char *in = "What is the WASI component model?";
    query_plan_t a = {0}, b = {0};
    CK(query_plan_build(in, strlen(in), 4, &a) == 0, "plan a");
    CK(query_plan_build(in, strlen(in), 4, &b) == 0, "plan b");
    CK(a.count == b.count, "count equal");
    for (size_t i = 0; i < a.count && i < b.count; i++) {
        CK(strcmp(a.items[i].text,        b.items[i].text)        == 0, "text equal");
        CK(strcmp(a.items[i].perspective, b.items[i].perspective) == 0, "persp equal");
    }
    /* Single-query contract (query.c): the old 4 synthetic perspectives were
       removed; the plan is one "query" item carrying the original
       (lowercased, whitespace-collapsed) text. */
    CK(a.count == 1, "single query");
    if (a.count == 1) {
        CK(strcmp(a.items[0].perspective, "query") == 0, "query perspective");
        CK(strcmp(a.items[0].text, "what is the wasi component model?") == 0,
           "text is lowercased original");
    }
    query_plan_free(&a); query_plan_free(&b);
}

static void test_query_empty(void) {
    query_plan_t p = {0};
    CK(query_plan_build("", 0, 4, &p) != 0, "empty input rejected");
    const char *stops = "the and of";
    CK(query_plan_build(stops, strlen(stops), 4, &p) != 0,
       "stopwords only rejected");
}

static void test_query_dedup(void) {
    /* Single-query contract: repeats are kept in the emitted text (the
       deduped token join is only a fallback). First-occurrence token order
       is still exercised via the determinism test. */
    const char *in = "wasi component model wasi model component";
    query_plan_t p = {0};
    CK(query_plan_build(in, strlen(in), 4, &p) == 0, "dedup plan ok");
    if (p.count > 0) {
        CK(strcmp(p.items[0].text, "wasi component model wasi model component") == 0,
           "plan text preserves original input");
    }
    query_plan_free(&p);

    /* Context concatenation case: prior turn "What is WASI?" +
       current "who is developing wasi?" -> emitted as one combined query. */
    const char *ctx = "What is WASI? who is developing wasi?";
    query_plan_t q = {0};
    CK(query_plan_build(ctx, strlen(ctx), 4, &q) == 0, "ctx plan ok");
    if (q.count > 0) {
        CK(strcmp(q.items[0].text, "what is wasi? who is developing wasi?") == 0,
           "context concat emitted as single query");
    }
    query_plan_free(&q);
}

static void test_rank_golden(void) {
    rank_breakdown_t br;
    CK(rank_result("WASI component model",
                   "WASI component model",
                   "Reference", 0.0, &br) == 0, "rank call");
    CK(br.lexical_fit == 1.0, "lex 1.0");
    CK(br.phrase_fit  == 1.0, "phrase 1.0");
    CK(br.rank_score > 0.7 && br.rank_score <= 1.0, "score in range");

    CK(rank_result("WASI component model", "unrelated page",
                   "nothing here", 0.0, &br) == 0, "rank unrelated");
    CK(br.lexical_fit == 0.0, "lex 0");
    CK(br.phrase_fit  == 0.0, "phrase 0");
    CK(br.rank_score >= 0.0 && br.rank_score <= 1.0, "score bounded");

    rank_breakdown_t hi;
    CK(rank_result("wasi", "wasi", "", 1.0, &hi) == 0, "rank auth");
    CK(hi.authority  == 1.0, "auth kept");
    CK(hi.rank_score <= 1.0, "score <= 1 with authority");
}

static void test_protocol(void) {
    const char *req =
        "{\"protocol\":\"msearch/0.1\",\"type\":\"request\","
        "\"request_id\":\"000001\",\"mode\":\"rank\","
        "\"input\":{\"text\":\"What is WASI?\"},"
        "\"budget\":{\"queries\":3,\"results_per_query\":5}}";
    protocol_request_t r; memset(&r, 0, sizeof r);
    int rc = protocol_decode_request(req, strlen(req), &r);
    CK(rc == 0, "decode ok");
    if (rc == 0) {
        CK(r.text != NULL && strcmp(r.text, "What is WASI?") == 0, "text extracted");
        CK(r.mode != NULL && strcmp(r.mode, "rank")         == 0, "mode extracted");
        CK(r.max_queries == 3, "queries");
        CK(r.max_results_per_query == 5, "results_per_query");
    }
    protocol_free_request(&r);

    const char *bad = "{\"protocol\":\"msearch/0.2\",\"type\":\"request\"}";
    protocol_request_t b; memset(&b, 0, sizeof b);
    CK(protocol_decode_request(bad, strlen(bad), &b) != 0, "bad protocol rejected");
    protocol_free_request(&b);

    const char *trunc = "{\"protocol\":\"msearch/0.1\",";
    protocol_request_t t2; memset(&t2, 0, sizeof t2);
    CK(protocol_decode_request(trunc, strlen(trunc), &t2) != 0, "truncated rejected");
    protocol_free_request(&t2);
}

int main(void) {
    test_query_determinism();
    test_query_empty();
    test_query_dedup();
    test_rank_golden();
    test_protocol();
    if (fails) { fprintf(stderr, "%d failure(s)\n", fails); return 1; }
    printf("all tests passed\n");
    return 0;
}