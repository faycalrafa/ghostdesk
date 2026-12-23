# tests — context

One job: JavaScript unit tests, web smoke tests, and cross-platform contract tests.

## Public interfaces

- `*.test.mjs` — run via `node --test tests/*.test.mjs`.
- `web_smoke.py` — headless smoke check for static viewer assets.
- `linux/`, `windows/`, `e2e/` — host HTTP contract and smoke suites.

## Invariants and gotchas

- No `tests/macos/` (Apple dropped).
- Every new feature or config preset ships with deterministic automated tests.

## Applies

- `icm/_rules/04-testing-and-verification.md` — verification gates
- `icm/_rules/11-stack-adapters.md` — exact test commands
