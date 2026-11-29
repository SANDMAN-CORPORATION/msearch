# 5. Functional Specification

## 5.1 Request lifecycle

A valid question follows this logical path:

`PARSE → SESSION_RECORD → CONTEXT → PLAN → SEARCH_DISPATCH → SEARCH_COLLECT → RETRIEVE → RANK → RESPOND`

Later modes extend the path:
- INVESTIGATE: `SELECT → FETCH → EXTRACT → INDEX/PASSAGE → EVIDENCE → GATE`
- RESEARCH: `GATE → GAP_ANALYSIS → DERIVE_QUERIES → PLAN → ...`

## 5.2 Query planning

Input is normalized deterministically:
- ASCII case-folding for ASCII characters;
- tokenization;
- basic stopword removal;
- short-token filtering, with meaningful numbers/acronyms retained;
- adjacent bigram generation;
- deterministic candidate ordering.

Unicode text is preserved. Full Unicode case folding, embeddings, ontology resolution, and model-based semantic parsing are not required in the initial planner.

`perspectives=auto` may produce up to four perspectives, subject to query budget:
- `base`;
- `definition`;
- `implementation`;
- `research`.

The planner must not exceed the request's query budget. If it cannot derive a usable query, it reports the condition instead of inventing terms.

## 5.3 Search invocation

Every valid question invokes the search subsystem. With a populated corpus and no network, native retrieval remains available. With an empty corpus, native retrieval returns zero candidates as a normal result.

Search acquisition and corpus retrieval are separate:
- retrieval reads the existing corpus;
- acquisition adds new material through an explicit operation;
- optional external providers may later discover candidate URLs, but do not replace native retrieval.

## 5.4 Native retrieval

Native retrieval uses FTS5 over passage text. It:
- builds a deterministic MATCH expression;
- returns no candidates without executing SQL when the expression is empty;
- retrieves at most K=100 candidates in the initial native implementation;
- orders candidates by `bm25(passage_fts) ASC, rowid ASC`;
- maps each candidate to its page, source, and canonical/final URL metadata.

The rowid tie-break makes candidate selection deterministic for a fixed corpus/index state.

## 5.5 Ranking

The initial retrieval score retains the established normalized components:

`rank_score = 0.60 × lexical_fit + 0.20 × phrase_fit + 0.10 × authority + 0.10 × novelty`

Each component is normalized to [0,1]. The score is a retrieval ordering aid, not an evidence probability.

Native retrieval sets `novelty = 1.0`, because each native result is a specific passage rather than a repeated provider URL. This makes score semantics origin-sensitive. Scores are comparable within a retrieval origin; consumers MUST NOT assume exact cross-origin comparability. `origin` accompanies every result score.

Diversity is a selection constraint, not another relevance component.

## 5.6 Acquisition

The explicit acquisition command is:

`msearch add URL`

M2 behavior:
- one URL per invocation;
- no URL input from stdin;
- URL is validated and canonicalized before fetch;
- an already-present canonical URL is a successful no-op;
- a successful fetch creates domain/source/link/page records and zero or more passages transactionally;
- zero-passage pages are valid stored pages;
- fetch or database failure exits non-zero;
- cancellation aborts the transfer and rolls back the transaction.

The human-readable output is informational and not a stable scripting interface. Exit status is contractual.

## 5.7 Investigation and research

INVESTIGATE and RESEARCH are future capabilities until their milestones are complete. They must return `capability_unavailable` when invoked prematurely.

RESEARCH operates under explicit query/page/time/byte/pass budgets. A research loop terminates when the hard budget is exhausted or a pass yields fewer than K new unique passages and zero new independent roots, according to the frozen M4 termination rule.

## 5.8 Persistent memory operations

Normal research cannot mutate the persistent corpus. Later explicit operations may:
- promote a source;
- promote a link/page;
- update source policy;
- forget/remove selected persistent records under defined referential rules;
- recrawl or refresh material under a later refresh design.

These are explicit user-authorized transactions, not side effects of chat.
