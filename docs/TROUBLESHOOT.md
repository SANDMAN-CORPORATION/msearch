# Troubleshooting

msearch explains failures with a fix and offers to run it (confirm first; `--yes` for non-interactive).

## Common errors
- **provider_unavailable** — no/failed provider. Set `MSEARCH_PROVIDER=stub` for offline, or check the API key.
- **network_offline** — no connectivity. msearch falls back to Local Datasets; check network.
- **tool_missing** — a build tool is missing. Offered: `make -C msearch` (or `pkg install`).
- **model_missing** — Ollama not installed. Offered: `pkg install ollama` then `/model pull`.
- **corpus_corrupt** — corpus unreadable. Run `msearch doctor`; never auto-recreated.
- **bad_url** — invalid URL. Use an `http(s)` URL.
- **`no such table: page`** — fixed: native search schema-qualifies the attached corpus
  (`mem.`). If you see it, rebuild (`make clean && make`) and re-run; it should not recur.

## Empty corpus / no results
- A topic query on an empty corpus auto-seeds (bounded inline + background worker). If it
  still returns nothing, seed manually: `msearch add <url>` / `msearch crawl <url>` /
  `msearch crawl --seed-file <list>`, or set `MSEARCH_SEEDS`.
- Check the background worker: `msearch crawl --status` (frontier + last run). The worker
  drains automatically on POSIX; use `--no-worker`/`--foreground` to disable.

## Autofix
On failure msearch prints a card (message + fix + `run:`). It asks before running any fix.
Use `--yes` to auto-confirm (scripts/CI). Declining returns the manual `run:` command.

## Fallbacks
- Provider fails → next provider; offline → native FTS; cache miss → fetch.
- Empty results → hint to `msearch add <url>` / `msearch crawl <url>`.

## SSRF / redirect policy
- Redirects are same-host only by default. HTTPS→HTTP downgrades are rejected
  unless `MSEARCH_ALLOW_HTTP_DOWNGRADE=1` is set (logs a warning when allowed).
- URL userinfo (`user:pass@host`) is rejected. Non-globally-routable addresses
  (private, loopback, link-local, multicast, reserved) are blocked.