# Verification — Lightsout 3.6.0 (Details, Transfers, Folders)

Run slug: `3.6.0-details-transfers-folders` · Plan: `icm/specs/02-plan/output/master-plan.md` · 2026-12-30, after the second pass

## Commands run

| Check | Result |
|---|---|
| Linux: `build-full`, `build-headless`, `build-hooks`, `ctest` without `test_mdns` | 101 of 101 |
| `test_mdns` in its own network | pass |
| Android: unit tests, `lintDebug`, `minifyReleaseWithR8`, both debug apks | pass |
| Android: every `androidTest` class on an emulator (`android-shots`, 360 dp) | 43 of 43, pictures looked at; it found a hidden button in `My files` and cut text in `Transfers`, both fixed |
| Desktop: types, tests, build | 158 of 158 |
| `desktop-start`, `desktop-shots` (1180x760, 420x640) | no page errors; the page has no Node, network or key |
| `node --test tests/*.test.mjs` | 176 of 176 |
| `fetch-e2e` | all twelve stories, `old` against a 3.5.0 host |
| `net-e2e`, with `--android` | find, code, relay, node, off, android |
| `nearby-e2e`, `--chat`, `--android` | pass |
| `reach-e2e` | all seven stories |
| `link-e2e`, with `--android` | strict, blocked, lost, direct, phone |
| `relay-e2e` | pass |
| `server-e2e` | all, with a 3.4.0 host and a 0.2.0 server |
| `lightsout-relay:0.3.0` | published for amd64; `guide.sh` and the commands of `relay/README.md` start it |
| vectors (mail, pairing, reach, person), `masters-header --check` | pass |
| `links.py`, `check_caps.py`, `check_icm.py`, `check_ui.py` | 0 findings |

Three tests had races of their own, found under load: `MailTest`, `NearbyAutoTest` (both fixed) and `test_av` (failed once, not since; not fixed).

## Pending owner / gated checks

- Pixel 5 on Wi-Fi: 1920 pixels, at least 50 pictures a second, never under 25 for 2 s, at most 120 ms from a tap, viewing and controlling, as owner and as friend.
- By hand: `Connection` on each way, dimmed `Control` with Accessibility off, a large file paused and going on after a restart of the phone, `My files` with the access given and taken away.

The owner said yes to the release on 2026-12-30, before these two were done; they stay open in `icm/docs/roadmap-todos.md`.

## Release

Pushed to `main` as 3.6.0. Rollback: a PATCH release from `v3.5.0`; the data files that 3.6.0 adds are ignored by 3.5.0.

## Verdict

pass, apart from the pending checks above
