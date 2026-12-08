#ifndef LABELLED_CASES_H
#define LABELLED_CASES_H

/* Labelled evaluation corpus for the deterministic evidence gate (R4 / F-13).
 *
 * Each case pairs a query with a small corpus of single-sentence passages
 * carrying provenance (url, host, ownership_group). The harness materialises
 * each case into a fresh SQLite corpus, runs evidence_evaluate(), and compares
 * the deterministic gate output against the expected values below.
 *
 * exp_* columns are what the deterministic gate must emit (regression assertions).
 * gt_sufficient is the semantic ground truth used only for precision/recall
 * reporting; the gate is lexical, so some semantic positives are false
 * negatives (double negation, "not only ..."). Those are documented F-13
 * limitations and must never appear as false positives (sufficient=1 when
 * gt_sufficient=0).
 */
#define LAB_MAX_DOCS 4
#define LAB_N_CASES 11

typedef struct {
    const char *url;
    const char *host;
    const char *ownership_group;   /* NULL -> independence key derived from host */
    const char *passage;           /* single sentence, >= 20 chars */
} lab_doc_t;

typedef struct {
    const char *name;
    const char *query;
    int gt_sufficient;             /* semantic ground truth (metrics only) */
    int exp_support;
    int exp_contradict;
    int exp_unclassified;
    int exp_independent_groups;
    int exp_sufficient;            /* deterministic gate output */
    int ndocs;
    lab_doc_t docs[LAB_MAX_DOCS];
} lab_case_t;

extern const lab_case_t lab_cases[LAB_N_CASES];
extern const int lab_n_cases;

#endif
