#ifndef MSEARCH_EVIDENCE_H
#define MSEARCH_EVIDENCE_H
#include <stddef.h>

typedef struct sqlite3 sqlite3;

/* Normalized assertion fingerprint (FNV-1a hex of lowercased alnum tokens). */
void claim_fingerprint(const char *sentence, char out[17]);

/* Evidence gate (legacy threshold; new path uses evidence_evaluate). */
int evidence_gate(int passages, int groups, int scenarios);

/* A deterministic claim extracted from a passage (or transiently from live text). */
typedef struct {
    char text[512];
    char fingerprint[17];
    long long passage_id;
    long long page_id;
    char host[256];
    char url[1024];
} evidence_claim_t;

/* One scored evidence item with provenance. */
typedef struct {
    char text[512];
    char host[256];
    char url[1024];
    long long passage_id;
    long long snapshot_id;
    int independent;   /* 1 if this item's independence group is counted */
} evidence_item_t;

typedef struct {
    evidence_item_t supporting[32];
    int n_support;
    evidence_item_t contradicting[32];
    int n_contradict;
    int n_unclassified;
    int independent_groups;
    int sufficient;
    int contradictory;
} evidence_result_t;

/* ---- persistence accessors (db.c) ---- */
int page_snapshot_insert(sqlite3 *db, long long page_id, const char *content_hash,
                         int extraction_version, const char *note);
int evidence_link(sqlite3 *db, long long claim_id, const char *relation,
                  long long target_claim_id, long long source_id, double weight);
int source_set_lineage(sqlite3 *db, long long source_id, const char *publisher,
                       const char *ownership_group, const char *original_url);

/* ---- deterministic claim extraction (claims.c) ---- */
int claims_extract_for_page(sqlite3 *db, long long page_id);
int claims_extract_inmemory(const char *const *passages, int n,
                            evidence_claim_t *out, int max);

/* ---- independence + stance + evaluator (gate.c) ---- */
int evidence_evaluate(sqlite3 *db, const char *query,
                      const evidence_claim_t *extra, int n_extra,
                      evidence_result_t *out);

#endif