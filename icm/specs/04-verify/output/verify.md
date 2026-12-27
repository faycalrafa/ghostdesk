# Verification — Find everyone, call anyone (3.1.0)

Run slug: `reach-and-calls` · Plan: `icm/specs/02-plan/output/master-plan.md`

## Commands run

All on the development computer, 2026-12-28. Logs were kept in the session's scratch folder only.

| Command | Result |
|---|---|
| Build Linux full, headless, hooks | pass |
| `ctest` of `linux/build-full`, without `test_mdns` | run 1: 79/81 (`test_nearby` SIGPIPE, `test_nearby_tailnet` abort, while Android lint and R8 ran beside it); run 2: 81/81; three runs with `-j16`: 80/81 (`test_nearby_pairing`), 81/81, 81/81 |
| `test_mdns` in its own network | pass twice |
| `test_mdns` outside it (inside `scripts/build-local-deb.sh`) | fail, as expected while the installed host uses port 5353; the script stops there, so the packages were built by its single steps |
| TailRTC build and tests | pass |
| `reach-e2e` (seven stories) | pass 3 times |
| `net-e2e` (four stories) | 4 of 5 runs pass, later one more pass; one run beside the Android build failed `find` (`timed out: friends`) and `node` (no answer to a friend request) |
| `nearby-e2e` plain and `--chat` | pass 3 times |
| `nearby-e2e --android` | pass 3 times |
| `net-e2e --android` | pass once |
| `node --test tests/*.test.mjs` | 164 pass, 0 fail (first run: 2 failed, fixed, see below) |
| `tests/web_smoke.py` | pass |
| Desktop: `bun install`, types, `bun test`, build | pass, 112 tests, run twice |
| Android `testDebugUnitTest lintDebug minifyReleaseWithR8` | pass, 403 tests, 0 failed, 3 skipped |
| Android `testDebugUnitTest --rerun assembleDebug` | pass, 403 tests, 0 failed, 3 skipped |
| `.deb` packages full, headless, desktop (3.1.0) and `desktop-deb` | pass |
| `check_ui.py --base main` | ok, no finding |
| `links.py` | 74 files, 102 links, 0 broken |
| `check_caps.py` | 0 violations |
| `check_icm.py` | 0 violations |
| `check_icm.py --require-clean-specs` | 1 violation: this run is not archived yet (done after verification) |
| Live health check (`curl .../api/status`) | HTTP 403 from the installed 3.0.1 service, which was not touched |

Not run: the Android screen tests on an emulator, the Windows checks (paused), pictures of the site in a browser.

## Faults found and fixed (`icm/_rules/02-auto-plan.md` §5)

- `tests/name.test.mjs`: the new uinput device of Slice 18 was called `GhostDesk Pointer`; it is now
  `Lightsout Pointer` (`linux/src/input/tr_uinput_remote.{c,h}`).
- `tests/site.test.mjs`: the site had no `#next` block; added.
- The settings key of the outer search is `nearbyOuter`; `reach.md` R2 said `outer`.
- `linux/CONTEXT.md` had one paragraph twice; `android/CONTEXT.md` still named the removed live talk.

## Faults seen and not fixed (timing, under load)

- `test_nearby` (SIGPIPE) and `test_nearby_tailnet` (assertion at line 264): both fail the same way on a build of
  `main`, so they are older than this run.
- `test_nearby_pairing`: once, `B: got 3/passkey, want 2/`. The test reads the state of the attempt before; neither
  it nor the pairing code changed in this run. Not reproduced in 25 repeats.
- `net-e2e`: the one failed run above; cause not proven, load is the likely one.
- The build folders had kept the version 3.0.1 in their CMake cache; they were configured again with 3.1.0.

## Device tests

## Context Sync

- [x] `linux/CONTEXT.md`, `android/CONTEXT.md` updated (the others were updated by their slices)
- [x] `icm/docs/features.md`, now split into `icm/docs/features/`, `reach.md`, `history.md`, `roadmap-todos.md`,
  `site-coverage.json`, `README.md`, `site/`
- [ ] Run archived to `icm/_archive/runs/` and indexed

## Post-run repo status and audit

- **Repo status:** docs, site and two source lines changed, `icm/docs/features/` new; nothing committed.
- **Performance:** the debug APK grew by about 35 MB (WebRTC library).
- **Code architecture:** `check_caps.py` 0 violations.
- **Security:** no separate review was made in this slice.

## Decisions made (auto-proceed)

- The feature catalog passed 500 lines, so its details moved to `icm/docs/features/`
  (`icm/_rules/12-feature-catalog.md`); the summary table stayed.
- The `Talk Live` entry was removed, not marked deprecated; `history.md` keeps the record.
- The site's "Zero relay servers" became "No server of ours", as Internet reach can use public relays.

## Verdict

pass, with the timing faults above and the device tests still to do — recorded in `check.md`.
