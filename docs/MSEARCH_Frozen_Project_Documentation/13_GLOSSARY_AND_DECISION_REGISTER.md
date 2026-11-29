# 13. Glossary and Decision Register

## 13.1 Glossary

| Term | Meaning |
|---|---|
| Corpus | Persistent local collection of domains, sources, links, pages, passages, and indexes |
| Session | Disposable state for one active CLI/API interaction |
| Domain | Normalized host identity in the initial corpus model |
| Source | A logical source grouping; initially host + first path segment |
| Link | Canonical entry URL |
| Page | A fetched representation associated with one link |
| Passage | A normalized searchable text unit extracted from a page |
| Native retrieval | Retrieval from MSEARCH's own local corpus/index |
| Acquisition | Bringing a URL/page into the local corpus |
| Provider | Adapter that performs a defined acquisition/search task |
| Origin | Path by which a result was retrieved, e.g. native or external |
| discovered_via | How a page was first introduced to the corpus |
| Scenario | A perspective/context grouping used in later evidence analysis |
| Independent group | A source group provisionally based on normalized host |
| Claim | A cluster of passages sharing a normalized assertion sentence fingerprint |
| Evidence | A recorded support relationship between a passage and a claim/question |
| Research relevance | Claim-level assessment, separate from passage retrieval score |
| Retrieval score | Passage-level deterministic relevance score |
| Evidence gate | Explicit predicate deciding whether evidence is sufficient for a supported answer |

## 13.2 Frozen decisions

- MSEARCH is local-first and CLI-first.
- Native corpus retrieval is the core; external providers are optional acquisition adapters.
- Every valid question invokes the search subsystem, not necessarily a third-party service.
- Sessions are disposable; corpus memory persists.
- Normal research opens the corpus read-only.
- Explicit acquisition is a separate read-write transaction.
- The seven operations are FETCH, EXTRACT, INDEX, RETRIEVE, RANK, RELATE, EVIDENCE.
- Research state is primary; prose is a projection.
- Native retrieval uses FTS5 and deterministic candidate ordering.
- Initial candidate cap is K=100.
- Empty MATCH produces zero candidates without executing FTS5.
- Initial retrieval score is `0.60 lexical + 0.20 phrase + 0.10 authority + 0.10 novelty`.
- Native novelty is fixed at 1.0; scores are origin-sensitive.
- M2 passage extraction uses block-level HTML elements, normalized text, 20–2,000 character bounds, within-page deduplication, and contiguous ordinals from 1.
- M2 does not extract links or consult robots.txt.
- M2 duplicate canonical URL behavior is successful no-op; no refetch/replace.
- M2 page final URL is canonicalized; final URL is not unique.
- M2 source grouping is host + first path segment.
- M2 fetch security includes HTTP(S)-only, no userinfo, same-host/same-scheme redirects, strict IP checks, and address pinning.
- M4 claim identity is normalized sentence fingerprint; claim and passage membership have explicit tables.
- M4 claim scoring is a separate `claim_scored` event after passage result events.
- Evidence gate defaults: ≥3 passages, ≥2 independent groups, ≥2 scenarios.
- AI is optional, task-scoped, and subordinate to evidence/policy.
- Unknown future corpus schema versions are refused; corruption is never auto-recreated.

## 13.3 Deferred by milestone

| Capability | Milestone |
|---|---|
| Full link extraction and controlled discovery | M3 |
| robots.txt and discovery politeness policy | M3 |
| Scenario/source-scenario metadata | M3/M4 |
| Claim clustering and evidence gate | M4 |
| Research loop | M4 |
| External discovery/acquisition providers | M5 |
| Explicit promotion, policy, forget, and recrawl operations | M5 |
| SimHash, derivative/citation relations, independent-root analysis | M6 |
| Optional AI provider and task execution | M7 |
| Local HTTP UI/API and concurrency | M8 |
| General contradiction detection | Not promised; only explicit methods when implemented |
| Browser rendering/JavaScript extraction | Deferred/not part of baseline |
| PDF/image/video extraction | Deferred/not part of M2 |
| Public suffix list / registrable-domain grouping | Deferred |
| DNS rebinding and connection-time IP verification | Later security hardening |
| Persistent raw-body cache | Optional future capability, not M2 |
| FTS5 tuning beyond the frozen baseline | Measurement-driven future work |

## 13.4 Explicit implementation-independent notes

The file tree is a recommended logical decomposition, not a mandated source layout. The SQL is the canonical logical schema, not a requirement to preserve a particular database file from an earlier project. Protocol names and data semantics are stable contracts; internal function names, build system, and source-file boundaries may be chosen by a fresh implementation.

## 13.5 Open calibration item

The M4 claim-level research relevance component weights are not specified in the available frozen baseline. The dimensions and separation from passage-level retrieval scoring are frozen, but numeric calibration must be recorded as an M4 gate decision using the acceptance corpus. Do not silently reuse the M2 retrieval weights for claim scoring.
