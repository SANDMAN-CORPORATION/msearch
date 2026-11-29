# 7. Search, Ranking, and Evidence Model

## 7.1 Three distinct questions

MSEARCH keeps three concepts separate:

1. **Retrieval:** did a passage match the query?
2. **Ranking:** how relevant is that passage to the query compared with other candidates?
3. **Evidence:** does the collected material sufficiently support the proposition being answered?

A high retrieval score is not proof. A large number of matching passages is not automatically independent support.

## 7.2 Query perspectives

The planner may derive multiple deterministic perspectives from the user's question. The initial perspective labels are `base`, `definition`, `implementation`, and `research`. Perspective generation is bounded by the query budget and recorded in the session.

## 7.3 FTS5 MATCH construction

The structured query plan becomes a simple FTS5 expression:
- no prefix operator;
- no NEAR operator;
- no user-supplied boolean syntax;
- clauses joined with AND;
- maximum of eight clauses;
- quoted multi-word phrases use double quotes.

When more than eight clauses are available:
1. select quoted phrases first, in planner order;
2. then select terms, in planner order;
3. drop a term if it is already contained in an accepted phrase;
4. stop at eight clauses.

If the resulting expression is empty, do not execute FTS5. Return zero candidates as a normal ranked outcome.

The eight-clause AND policy is intentionally strict for the initial native retrieval path. Later tuning may introduce alternative clause policies only through measured acceptance tests.

## 7.4 Candidate selection

- K = 100 in the initial native retrieval.
- Candidate order: `bm25(passage_fts) ASC, rowid ASC`.
- The latency gate applies to the worst-case supported expression, including phrases and the full K=100 candidate limit.
- K may be adjusted in a later milestone if measured recall requires it; any change must be benchmarked and versioned.

## 7.5 Retrieval score

The initial score is:

`retrieval_score = 0.60 lexical_fit + 0.20 phrase_fit + 0.10 authority + 0.10 novelty`

All components are normalized to [0,1].

- `lexical_fit`: weighted query terms found in passage/title/snippet fields, divided by total weighted terms.
- `phrase_fit`: exact candidate phrase match, normalized to 0 or 1 in the initial simple implementation.
- `authority`: source authority value normalized to [0,1]; absent source authority contributes 0.
- `novelty`: repeated retrieval-unit penalty within the current request. For native passage retrieval it is fixed at 1.0; native passages are not penalized merely because they share a page URL.

Diversity is applied as a selection constraint after ranking, not folded into the relevance score.

Scores are origin-sensitive. A native score and a future external-provider score must not be assumed directly comparable without calibration.

## 7.6 Claim and research relevance

M4 defines a claim as a normalized assertion sentence fingerprint. A claim cluster contains passages with the same fingerprint. The persistent schema stores:
- claim identity/fingerprint;
- representative passage;
- first-seen timestamp;
- claim-to-passage membership.

The claim-level research relevance score is emitted in a separate `claim_scored` event, not copied into every passage result. `result_ranked` remains passage-level.

The M4 score uses the frozen conceptual dimensions:
- exact/related support recurrence across independent groups (a merged support signal, avoiding double-counting two highly correlated counts);
- scenario diversity across sources/scenarios.

Scenario diversity uses a cap of five distinct scenarios for normalization. Independence is initially grouped by normalized host and is explicitly provisional; publisher/ownership relations are improved in the relation milestone.

The precise calibrated numeric weights are an M4 calibration artifact and must be frozen with the M4 implementation gate; they are not inferred from the M2 retrieval formula.

## 7.7 Evidence gate

The initial M4 evidence sufficiency defaults are:
- at least 3 supporting passages;
- at least 2 independent groups;
- at least 2 scenarios.

The gate is a predicate over explicit evidence records, not a prose impression. A supported answer must cite actual passage/evidence identifiers. If the predicate is not satisfied, the system returns insufficient evidence rather than manufacturing confidence.

## 7.8 Contradictions

MSEARCH does not claim general deterministic natural-language contradiction detection. It may later detect explicit numeric/date conflicts using defined heuristics or use an optional model task. The method and limitations must be visible. Absence of contradiction detection is not proof of agreement.
