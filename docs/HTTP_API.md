# msearch HTTP API

msearch exposes a local HTTP server that speaks the same NDJSON protocol as the CLI.

## Start

```sh
msearch serve 8765
# listening on http://127.0.0.1:8765
```

## Request

```
GET /search?q=<url-encoded query>&mode=<rank|investigate|research>
```

- `q` (required): the question. `+` → space, `%XX` decoded.
- `mode` (optional): `rank` (default), `investigate`, or `research`.

## Response

`Content-Type: application/x-ndjson` — one JSON object per line:

```json
{"protocol":"msearch/0.1","type":"event","event":"started","data":{}}
{"protocol":"msearch/0.1","type":"event","event":"query_planned","data":{"perspective":"base","query":"wasi component model"}}
{"protocol":"msearch/0.1","type":"event","event":"search_started","data":{}}
{"protocol":"msearch/0.1","type":"event","event":"result_ranked","data":{"url":"...","title":"...","rank_score":0.82}}
{"protocol":"msearch/0.1","type":"event","event":"completed","data":{"status":"ranked","mode":"rank","queries":4,"results":12,"sources":8}}
```

### Event types

| Event | Meaning |
|---|---|
| `started` | Request accepted. |
| `query_planned` | A planned perspective + query. |
| `search_started` / `search_completed` | Provider dispatch per query. |
| `result_ranked` | A ranked result with score breakdown. |
| `page_fetched` / `page_extracted` | (investigate) a page fetched/extracted. |
| `evidence_updated` | (investigate/research) evidence counts + sufficiency. |
| `claim_scored` | (research) claim clusters + gate result. |
| `completed` | Terminal status (`ranked`/`answered`/`insufficient_evidence`/`search_failed`/`budget_exhausted`/`cancelled`). |
| `error` | A provider/retrieval error. |

## Examples

```sh
curl "http://127.0.0.1:8765/search?q=wasi"
curl "http://127.0.0.1:8765/search?q=wasi&mode=investigate"
```

## Notes

- The server binds to loopback only (127.0.0.1).
- One request at a time (single-threaded).
- SIGINT stops the server.