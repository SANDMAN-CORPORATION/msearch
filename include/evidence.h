#ifndef MSEARCH_EVIDENCE_H
#define MSEARCH_EVIDENCE_H
#include <stddef.h>

/* Normalized assertion fingerprint (FNV-1a hex of lowercased alnum tokens). */
void claim_fingerprint(const char *sentence, char out[17]);

/* Evidence gate: >=3 passages, >=2 independent groups, >=2 scenarios. */
int evidence_gate(int passages, int groups, int scenarios);

#endif