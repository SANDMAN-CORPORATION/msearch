# 3. Product and User Experience

## 3.1 Interaction model

MSEARCH begins as a CLI assistant:

```text
$ msearch
MSEARCH ready. Native corpus: available.
> What is the WASI component model?
...
> 
```

A blank input exits the interactive session. A one-shot invocation is also supported:

```text
$ msearch "What is the WASI component model?"
```

The exact visual presentation may evolve. The event and status semantics are the contract.

## 3.2 What the user should see

For a normal question, the interface should make visible:
1. request accepted;
2. planned search perspectives and query strings;
3. native search started/completed;
4. result ranking and score breakdown;
5. relevant source/page/passage references;
6. evidence state and limitations;
7. terminal status.

The interface should not imply that a query was sent to an external service when only native retrieval occurred.

## 3.3 Modes

- **RANK:** execute query planning, retrieval, deterministic ranking, and report ranked results. This is the initial implemented research mode.
- **INVESTIGATE:** later mode that fetches selected pages, extracts passages, and evaluates evidence.
- **RESEARCH:** later iterative mode that identifies evidence gaps, derives additional queries, and repeats under a hard budget.

Reserved modes MUST return `capability_unavailable` until implemented. They MUST NOT pretend to perform the future workflow.

## 3.4 Empty corpus behavior

An empty corpus is not a failure. The CLI should say, in plain language:

> The local corpus is empty. Add a URL with `msearch add URL` to seed it.

The search subsystem still runs and returns zero native candidates. The terminal status remains a normal ranked result set with zero results, not a fabricated answer.

## 3.5 Result presentation

A native result represents a passage. It carries:
- `origin = native`;
- `provider = native`;
- `page_id` and `passage_id`;
- `url = page.final_url`;
- `title = page.title`, nullable;
- `snippet = matched passage text`, truncated to at most 400 characters;
- ranking score and component breakdown.

For future external acquisition/discovery results, origin describes the retrieval path, not how the URL was first discovered. A page later retrieved from the local corpus is native even if its URL originally came from a provider.

External result payloads omit `page_id` and `passage_id` rather than emitting null placeholders.

## 3.6 Honest terminal states

The user-facing status vocabulary distinguishes:
- successful ranking, including zero results;
- sufficient evidence;
- insufficient evidence;
- conflicting evidence where a defined method detects it;
- search/provider failure;
- fetch/extraction failure;
- exhausted budget;
- unavailable capability;
- cancellation;
- internal error.

The system MUST NOT use “conflicting evidence” as a generic synonym for uncertainty. Contradiction detection requires an explicit heuristic or optional model task and must be labeled accordingly.
