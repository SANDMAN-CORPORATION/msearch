# Troubleshooting

msearch explains failures with a fix and offers to run it (confirm first; `--yes` for non-interactive).

## Common errors
- **provider_unavailable** — no/failed provider. Set `MSEARCH_PROVIDER=stub` for offline, or check the API key.
- **network_offline** — no connectivity. msearch falls back to Local Datasets; check network.
- **tool_missing** — a build tool is missing. Offered: `make -C msearch` (or `pkg install`).
- **model_missing** — Ollama not installed. Offered: `pkg install ollama` then `/model pull`.
- **corpus_corrupt** — corpus unreadable. Run `msearch doctor`; never auto-recreated.
- **bad_url** — invalid URL. Use an `http(s)` URL.

## Autofix
On failure msearch prints a card (message + fix + `run:`). It asks before running any fix.
Use `--yes` to auto-confirm (scripts/CI). Declining returns the manual `run:` command.

## Fallbacks
- Provider fails → next provider; offline → native FTS; cache miss → fetch.
- Empty results → hint to `/msearch add <url>`.

## Diagnostics
`msearch doctor` — tools, corpus, provider, grammars, LSP, msearch.
`msearch cache status|clear` — result cache (24h TTL).