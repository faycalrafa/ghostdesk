# tests — context

One job: JavaScript unit tests, web smoke tests, and cross-platform contract tests.

## Public interfaces

- `*.test.mjs` — run via `node --experimental-default-type=module --test tests/*.test.mjs`. Includes `quality`, `control-center`, `hud`, `gamepad`, `gamepad-ui`, `gamepad-edit` and `gamepad-physical`.
- `web_smoke.py` — headless smoke check for static viewer assets; passes when the last line starts `web_smoke.py: PASS`. Includes the physical controller flow (`e2e/smoke/gamepad_checks.py`).
- `.blocks/web-shots.py` — screenshots with overflow and touch-target audit (mock host, not a real one).
- `linux/`, `windows/`, `e2e/` — host HTTP contract and smoke suites.

## Invariants and gotchas

- No `tests/macos/` (Apple dropped).
- The web smoke "presentation watchdog" check is intermittent; it predates the Control Center and gamepad work.
- Linux C tests live in `linux/tests/`; `test_mdns` needs an isolated network namespace while GhostDesk runs on the machine (command in `icm/_rules/11-stack-adapters.md`).
- Every new feature or config preset ships with deterministic automated tests.

## Applies

- `icm/_rules/04-testing-and-verification.md` — verification gates
- `icm/_rules/11-stack-adapters.md` — exact test commands
