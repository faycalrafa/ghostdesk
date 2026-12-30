# Verification — A relay that carries everything

Run slug: `relay-for-everything` · Plan: `../02-plan/master-plan.md`

## Commands run (2026-12-30, on the final code, one computer)

| Command | Result |
|---|---|
| `RELAY_TEST` (clippy, all tests) | pass |
| `LINUX_TEST` | pass, 97/97 |
| `ANDROID_TEST` and `:app:assembleRelease` (R8) | pass |
| `DESKTOP_TEST` | pass, 147/0 |
| `node --test tests/*.test.mjs` | pass, 176/0 |
| `link-e2e` strict, blocked, lost, direct | pass, three times in a row |
| `link-e2e --android` phone | pass |
| `server-e2e` stranger, limits, private, old, old-two, old-server, quiet | pass |
| `relay-e2e` | pass, 11/11 |
| `reach-e2e`, `net-e2e`, `net-e2e --android`, `nearby-e2e`, `nearby-e2e --chat` | pass |
| `fetch-e2e` | pass (all but `lan` in the whole run, where the test read a half-written key; that and two others again: pass) |
| `relay/tests/guide.sh` | pass, 11 checks |
| `links.py`, `check_caps.py`, `check_icm.py`, `check_ui.py --base main` | pass |

## Not run

- `UI_CHECK` pictures of the pages `Servers` on phone and desktop; `nearby-e2e --android`.
- Everything of the final gated step: no public server, no two real networks, no `linux/arm64` image.

## Audit

- **Security, fixed:** the id a device signs could be chosen by a friend's card; a withdrawn credential still made allocations; an evicted node's id stood in the log; a friend's `api_url` could name a private address.
- **Security, low, open:** in `ACCESS=public` anybody let in can take the 8 places of listeners for a key it knows, and knocks then come over Nostr only. `StreamSocket` over Bluetooth has no timeout, so `Accept` for a stranger's file over Bluetooth may not be seen on the phone (not checked).
- **Architecture:** `MasterHub.kt` and `relay/src/session.rs` stand at 500 lines; the next change there splits them.

## Decisions made

- Pushed with `id="next"` on the site, so that the push publishes no release: release, image and server wait for the owner.

## Verdict

pass
