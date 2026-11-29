# 9. Protocol and CLI Specification

## 9.1 Protocol

Canonical protocol: `msearch/0.1`.

Transport: NDJSON, one JSON object per line. The protocol is shared by CLI and future local HTTP consumers.

## 9.2 Request envelope

```json
{
  "protocol": "msearch/0.1",
  "type": "request",
  "request_id": "000001",
  "mode": "rank",
  "input": {
    "text": "What is the WASI component model?"
  },
  "search": {
    "perspectives": "auto",
    "use_memory": true,
    "recrawl_memory": false,
    "origins": [],
    "scenarios": [],
    "hosts": {
      "include": [],
      "exclude": []
    }
  },
  "budget": {
    "queries": 4,
    "results_per_query": 10,
    "pages": 8,
    "depth": 0,
    "seconds": 30,
    "bytes": 4000000,
    "parallel": 4
  },
  "model": {
    "enabled": false,
    "tasks": []
  },
  "response": {
    "include_queries": true,
    "include_links": true,
    "include_scores": true,
    "include_evidence": true
  }
}
```

The envelope is extensible. Unknown optional fields may be ignored according to protocol policy; malformed required fields produce a structured error. M0/M1-era compatibility fields do not imply that every field is active in every milestone.

## 9.3 Event vocabulary

Initial lifecycle events:
- `started`
- `query_planned`
- `search_started`
- `search_completed`
- `result_ranked`
- `completed`
- `error`
- `cancelled`

Later events:
- `page_fetched`
- `page_extracted`
- `evidence_updated`
- `research_pass`
- `claim_scored`

A result event includes `origin` and provider identity. Native result events include `page_id` and `passage_id`; external results omit these keys.

## 9.4 Result and claim event ordering

Passage-level `result_ranked` events may stream as ranking completes. In M4, claim clustering is a second pass. `claim_scored` events are emitted after the relevant `result_ranked` events and reference the already-emitted passage IDs. `completed` is emitted last.

This preserves streaming for passage results while allowing claim-level aggregation.

## 9.5 Terminal statuses

- `running`
- `ranked`
- `answered`
- `insufficient_evidence`
- `conflicting_evidence`
- `search_failed`
- `fetch_failed`
- `budget_exhausted`
- `capability_unavailable`
- `cancelled`
- `internal_error`

`ranked` includes zero results. `conflicting_evidence` is used only when a defined contradiction method has actually detected conflict.

## 9.6 Error model

Errors are machine-readable and identify:
- error code;
- human-readable message;
- stage;
- request ID where available;
- retryability where known.

Examples include malformed request, provider request invalid, memory unavailable, capability unavailable, fetch rejected, budget exceeded, and internal error.

## 9.7 CLI commands

Initial:
- `msearch` — interactive session;
- `msearch "question"` — one-shot question;
- `msearch add URL` — explicit acquisition.

`msearch add` with no URL prints usage to stderr and exits 1. It accepts one URL only and does not read URLs from stdin.

The human-readable output of `msearch add` is not a stable interface. It should report input URL, final URL when different, HTTP status, content type, body byte count, page ID, and passage count. A zero-passage outcome prints a warning but exits 0 if the page was successfully stored. A duplicate canonical URL is a successful no-op. Fetch/database failure and cancellation exit 1.

## 9.8 Memory state in responses

The response should expose corpus availability and mode, for example:

```json
{
  "memory": {
    "available": true,
    "mode": "readonly",
    "schema_version": 1,
    "corpus_schema_version": 1
  }
}
```

If unavailable, report the condition explicitly. Search failure is not implied merely because the corpus could not be opened; the system may continue only in a mode whose behavior is safe and clearly labeled.
