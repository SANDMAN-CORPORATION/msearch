# CLI Visualization

msearch renders results in the terminal (no GUI, no native deps), using the same
visual grammar data scientists expect.

## Charts
- **Sparklines** (Unicode `▁▂▃▄▅▆▇█`) — trends and distributions (e.g. passages per page).
- **Bar charts** — top hosts/sources by frequency.
- **Tables** — ranked results with score breakdown.
- **Gauge/heatmap** — evidence sufficiency (passages/groups/scenarios vs gate).

## Commands
```sh
msearch stats     # corpus overview with bar + sparkline
msearch viz       # (planned) render the last result set
msearch graph     # near-duplicate cluster count
```

## Export for external visualization
- `msearch export graph corpus.graphml` → load in Gephi / yEd / Observable.
- `msearch export md report.md` → Markdown report (tables + citations).
- `msearch export json` → feed Vega-Lite / Observable / custom dashboards.

## Design
- Pure C UTF-8 rendering; degrades to plain ASCII on non-UTF8 terminals.
- Deterministic: same data → same chart.
- No telemetry; all local.