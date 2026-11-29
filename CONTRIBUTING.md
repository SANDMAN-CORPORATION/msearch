# Contributing to msearch

Thank you for your interest in msearch, a product of Sandman Corporation.

## License

By contributing, you agree that your contributions are licensed under the
**PolyForm Noncommercial License 1.0.0** (see [LICENSE](LICENSE)), and you grant
Sandman Corporation the right to relicense contributions (including under a future
commercial or open-source license). Do not submit code you do not have the right to
license.

## Development

```sh
make          # build
make test     # run tests
make g0       # capability/performance gate
```

Requirements: C11 compiler, sqlite3, libcurl, make.

## Guidelines

- Keep the core deterministic and AI-free; optional model use must stay subordinate.
- Preserve observable behavior, data semantics, and security boundaries from the
  frozen spec in `docs/MSEARCH_Frozen_Project_Documentation/`.
- Add tests for new behavior; keep `make test` green.
- Match the existing C style (C11, 4-space indent, `snprintf` over `sprintf`).
- No GPL/AGPL-linked dependencies; external GPL tools only as separate processes.

## Pull requests

1. Fork and branch.
2. Make changes with tests.
3. Run `make && make test`.
4. Open a PR describing the change and referencing the spec section.
5. Sign off commits (DCO): `git commit -s`.

## Reporting security issues

Email `security@sandmancorporation.dev` privately; do not open public issues for
vulnerabilities.