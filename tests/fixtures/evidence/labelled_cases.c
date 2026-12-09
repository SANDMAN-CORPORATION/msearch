#include "labelled_cases.h"
#include <stddef.h>

const int lab_n_cases = LAB_N_CASES;

const lab_case_t lab_cases[LAB_N_CASES] = {
    {
        "support_independent",
        "sky blue",
        1,
        3, 0, 0, 3, 1,
        3,
        {
            { "https://a.lab/x1", "a.lab", NULL, "the sky is blue today" },
            { "https://b.lab/x1", "b.lab", NULL, "sky is blue and clear" },
            { "https://c.lab/x1", "c.lab", NULL, "today the sky is blue" },
            { NULL, NULL, NULL, NULL },
        },
    },
    {
        "support_mixed_ownership",
        "sky blue",
        1,
        3, 0, 0, 2, 1,
        3,
        {
            { "https://a.lab/x2", "a.lab", "acme", "the sky is blue today" },
            { "https://b.lab/x2", "b.lab", "acme", "sky is blue and clear" },
            { "https://c.lab/x2", "c.lab", "independent", "today the sky is blue" },
            { NULL, NULL, NULL, NULL },
        },
    },
    {
        "single_source",
        "sky blue",
        0,
        1, 0, 0, 1, 0,
        1,
        {
            { "https://a.lab/x3", "a.lab", NULL, "the sky is blue today" },
            { NULL, NULL, NULL, NULL },
            { NULL, NULL, NULL, NULL },
            { NULL, NULL, NULL, NULL },
        },
    },
    {
        /* Zero query overlap: the gate excludes non-overlapping claims from
           evaluation entirely (gate.c skips sc<=0), so nothing is counted —
           not even as unclassified. Sufficient must stay 0. */
        "no_overlap",
        "quantum computing",
        0,
        0, 0, 0, 0, 0,
        3,
        {
            { "https://a.lab/x4", "a.lab", NULL, "the sky is blue today" },
            { "https://b.lab/x4", "b.lab", NULL, "the sky is blue today" },
            { "https://c.lab/x4", "c.lab", NULL, "the sky is blue today" },
            { NULL, NULL, NULL, NULL },
        },
    },
    {
        "contradiction",
        "sky blue",
        0,
        0, 3, 0, 0, 0,
        3,
        {
            { "https://a.lab/x5", "a.lab", NULL, "the sky is not blue today" },
            { "https://b.lab/x5", "b.lab", NULL, "the sky is not blue today" },
            { "https://c.lab/x5", "c.lab", NULL, "the sky is not blue today" },
            { NULL, NULL, NULL, NULL },
        },
    },
    {
        /* Double negation ("not not") means affirmative, but the gate flags the
           negation cue and marks it contradictory -> false negative. Known F-13
           limitation; must not flip to sufficient=1. */
        "double_negation",
        "sky blue",
        1,
        0, 3, 0, 0, 0,
        3,
        {
            { "https://a.lab/x6", "a.lab", NULL, "the sky is not not blue today" },
            { "https://b.lab/x6", "b.lab", NULL, "the sky is not not blue today" },
            { "https://c.lab/x6", "c.lab", NULL, "the sky is not not blue today" },
            { NULL, NULL, NULL, NULL },
        },
    },
    {
        /* "not only ... but also" contains a negation cue; the gate marks it
           contradictory -> false negative. Known F-13 limitation. */
        "not_only",
        "sky blue",
        1,
        0, 3, 0, 0, 0,
        3,
        {
            { "https://a.lab/x7", "a.lab", NULL, "the sky is not only blue but also clear today" },
            { "https://b.lab/x7", "b.lab", NULL, "the sky is not only blue but also clear today" },
            { "https://c.lab/x7", "c.lab", NULL, "the sky is not only blue but also clear today" },
            { NULL, NULL, NULL, NULL },
        },
    },
    {
        "syndicated_same_ownership",
        "sky blue",
        0,
        3, 0, 0, 1, 0,
        3,
        {
            { "https://a.lab/x8", "a.lab", "acme", "the sky is blue today" },
            { "https://b.lab/x8", "b.lab", "acme", "the sky is blue today" },
            { "https://c.lab/x8", "c.lab", "acme", "the sky is blue today" },
            { NULL, NULL, NULL, NULL },
        },
    },
    {
        /* Whole-word boundary: "pineapple" must not match query term "apple".
           Zero whole-word overlap -> excluded from evaluation (unclassified
           counts only partial-overlap claims), so all counts stay 0. */
        "whole_word_boundary",
        "apple",
        0,
        0, 0, 0, 0, 0,
        3,
        {
            { "https://a.lab/x9", "a.lab", NULL, "pineapple is sweet today" },
            { "https://b.lab/x9", "b.lab", NULL, "pineapple is sweet today" },
            { "https://c.lab/x9", "c.lab", NULL, "pineapple is sweet today" },
            { NULL, NULL, NULL, NULL },
        },
    },
    {
        "quoted_claim",
        "sky blue",
        1,
        3, 0, 0, 3, 1,
        3,
        {
            { "https://a.lab/x10", "a.lab", NULL, "the 'sky' is blue today" },
            { "https://b.lab/x10", "b.lab", NULL, "the 'sky' is blue today" },
            { "https://c.lab/x10", "c.lab", NULL, "the 'sky' is blue today" },
            { NULL, NULL, NULL, NULL },
        },
    },
    {
        "multiple_scenarios",
        "sky blue",
        1,
        3, 0, 0, 3, 1,
        3,
        {
            { "https://a.lab/x11", "a.lab", NULL, "the sky is blue today" },
            { "https://b.lab/x11", "b.lab", NULL, "sky is blue and clear" },
            { "https://c.lab/x11", "c.lab", NULL, "today the sky is blue" },
            { NULL, NULL, NULL, NULL },
        },
    },
};
