# 10. Workflows and State Machines

## 10.1 Startup workflow

1. Parse CLI arguments and environment configuration.
2. Locate corpus database.
3. If absent, initialize only through the explicit first-run bootstrap.
4. Validate integrity and schema versions.
5. Open corpus read-only for ordinary research.
6. Create the in-memory session database.
7. Attach corpus as `mem` read-only.
8. Emit startup/capability state.
9. Enter interactive loop or process one-shot request.

## 10.2 Question workflow

```text
IDLE
  → PARSE
  → SESSION_RECORD
  → CONTEXT
  → PLAN
  → SEARCH_DISPATCH
  → SEARCH_COLLECT
  → RETRIEVE
  → RANK
  → RESPOND
  → IDLE
```

Failure transitions:
- malformed input → ERROR;
- no usable native MATCH expression → normal zero-candidate result;
- empty corpus → normal zero-candidate result plus guidance;
- provider/retrieval failure → SEARCH_FAILED or partial result as specified;
- budget exhaustion → BUDGET_EXHAUSTED;
- SIGINT → CANCELLED.

## 10.3 Acquisition workflow

```text
msearch add URL
  → VALIDATE URL
  → CANONICALIZE
  → CHECK DUPLICATE
  → OPEN CORPUS RW
  → BEGIN TRANSACTION
  → RESOLVE + SSRF CHECK
  → FETCH
  → VALIDATE REDIRECTS
  → CLASSIFY CONTENT
  → EXTRACT TITLE/PASSAGES
  → CREATE DOMAIN/SOURCE/LINK/PAGE
  → INSERT PASSAGES
  → INSERT FTS ROWS
  → COMMIT
  → REPORT
```

Any failure after transaction start causes rollback. Duplicate URL exits successfully without fetching or mutating existing rows.

## 10.4 Persistent corpus lifecycle

```text
LOCATE
  ├─ absent → explicit initialize → validate
  ├─ present/valid → validate version
  └─ present/corrupt → refuse; do not recreate

NORMAL SESSION:
  OPEN READ-ONLY → ATTACH AS mem → READ → DETACH → CLOSE

ACQUISITION:
  OPEN READ-WRITE AS MAIN → TRANSACTION → WRITE → COMMIT/ROLLBACK → CLOSE
```

## 10.5 Session lifecycle

`create → active → completed/cancelled → destroy`

The session database is not the persistent corpus. The session database is destroyed at process exit. Persistent corpus records survive.

## 10.6 Research workflow (future)

```text
QUESTION
  → PLAN
  → RETRIEVE
  → RANK
  → SELECT
  → FETCH/EXTRACT/INDEX
  → BUILD EVIDENCE
  → APPLY GATE
  → IDENTIFY GAPS
  → DERIVE QUERIES
  → NEXT PASS or TERMINATE
```

Termination occurs on hard budget or when a pass yields fewer than K new unique passages and zero new independent roots. This is a bounded research loop, not an unbounded crawler.

## 10.7 Cancellation

SIGINT sets a cancellation flag. Active dispatch/fetch work is stopped where supported. Acquisition aborts the transfer and rolls back. Session state is closed and destroyed. The persistent corpus is unchanged unless an explicit transaction has already committed.
