# tests — context

One job: JavaScript unit tests, web smoke tests, and cross-platform contract tests.

## Public interfaces

- `*.test.mjs` — run via `node --experimental-default-type=module --test tests/*.test.mjs`. Includes `quality`, `control-center`, `hud`, `gamepad`, `gamepad-ui`, `gamepad-edit` and `gamepad-physical`.
- `web_smoke.py` — headless smoke check for static viewer assets; passes when the last line starts `web_smoke.py: PASS`. Includes the physical controller flow (`e2e/smoke/gamepad_checks.py`).
- `.blocks/web-shots.py` — screenshots with overflow and touch-target audit (mock host, not a real one).
- `.blocks/nearby-e2e.py` — two real hosts find each other, pair both ways and exchange files in an isolated network; `--android` runs the Android code against one host.
- `.blocks/reach-e2e.py` (with `reach_net.py`) — hosts in network namespaces find and reach each other: two interfaces, no multicast, two routers with chat and a file, default route on the other interface; needs a build with `-DGHOSTDESK_TEST_HOOKS=ON`; runs in CI.
- `.blocks/pairing-vectors.py` — writes and checks `fixtures/nearby-pairing.json` with a third, independent implementation.
- `.blocks/live-fps.py` — measured frame rate per quality on a real host.
- `.blocks/person-vectors.py` — writes and checks `fixtures/person-cards.json`, the person card vectors read by the Linux and Android tests; `.blocks/nearby-e2e.py --chat` runs the chat story between three hosts.
- `fixtures/` — one recorded nearby request, the two forms of the nearby hello, pairing vectors (`nearby-pairing.json`), and test certificates (no private keys), read by the Linux and Android tests.
- `hub*.test.mjs` and `cast-player.test.mjs` — the models of the local hub pages (`hub-cast` among them) and the cast player; the 2.2.0 tests have not been run yet.
- `linux/`, `windows/`, `e2e/` — host HTTP contract and smoke suites.

## Invariants and gotchas

- No `tests/macos/` (Apple dropped).
- The web smoke "presentation watchdog" check is intermittent; it predates the Control Center and gamepad work.
- Linux C tests live in `linux/tests/`; `test_mdns` needs an isolated network namespace while Lightsout runs on the machine (command in `icm/_rules/11-stack-adapters.md`).
- What needs a test: `icm/_rules/04-testing-and-verification.md` §2

## Applies

- `icm/_rules/04-testing-and-verification.md` — verification gates
- `icm/_rules/11-stack-adapters.md` — exact test commands
