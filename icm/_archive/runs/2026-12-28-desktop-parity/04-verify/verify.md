# Verification — desktop-parity

Run slug: `desktop-parity` · Plan: `icm/_archive/runs/2026-12-28-desktop-parity/02-plan/master-plan.md` (historical)

## Commands run

| Command | Result |
|---|---|
| TailRTC build and `ctest -j9` | pass, 9/9 |
| Linux `build-full` and `ctest -j4 -E '^test_mdns$'` | pass, 84/84 |
| `test_mdns` alone under `unshare -rn` | pass, 1/1 |
| Linux `build-headless` | pass |
| `build-hooks`, `reach-e2e.py`, `net-e2e.py` | pass, all stories `ok` |
| `node --test tests/*.test.mjs` | pass, 174/174 |
| `tests/web_smoke.py` | pass, 0 errors |
| desktop: install, types, `bun test`, build | pass, 134/134 (run again after the fix below) |
| Android `testDebugUnitTest`, `lintDebug`, `minifyReleaseWithR8`, `assembleDebug` | pass (Gradle reused slice 18's outputs, unchanged inputs) |
| Android `testDebugUnitTest --rerun` | first real run: 443 tests, 1 failure (`NearbyAutoTest` `aFalseDeviceGetsOneProofAndFivePauseBothDirections`, timing, 4 skipped); one rerun passed |
| `check_ui.py` | pass, `"ok": true` |
| `python3 -I icm/_tools/links.py` | pass, 0 broken |
| `python3 -I icm/_tools/check_caps.py` | pass, 0 violations |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | run after the archive; see `check.md` |

Not run: `androidTest` (no device), screenshot blocks (owner asks only). No screenshot was looked at again in stage 04;
the UI notes are those of the slices in `changes.md`.

## Context Sync

- [x] `android/`, `desktop/`, `linux/`, `site/` `CONTEXT.md` updated by the slices
- [x] `AGENTS.md`: no module or route map change
- [x] `icm/_rules/` 05, 09, 11 updated
- [x] `icm/docs/` (features, reach, roadmap, ui-kit, site-coverage) and `history.md` updated
- [x] Run archived to `icm/_archive/runs/2026-12-28-desktop-parity/` and indexed

## Post-run repo status and audit

- **Repo status:** `main`, level with `origin/main`, nothing committed; 176 modified files and the run's new files.
  No build output, package, log, key file or binary among them.
- **Review scope:** secret and artifact scan of the whole diff; code read for the new foreign-input parsers, `clip`,
  `face`, the code (R13), the link handling and the control link. Not a line-by-line review of all 176 files.
- **Secrets:** none found. The `secret` values in `tests/fixtures/{control-link,face}.json` are test vectors; addresses
  in tests and fixtures are made-up private ones.
- **Security, low, fixed:** `desktop/src/ui/devices/AddPerson.tsx`: a friend code with white space inside `add` showed
  `Find` although the host, which drops white space, would send the request on that click. Both now read it the same way.
- **Security, accepted (plan, Risks):** Internet on by default; the control page comes from GitHub Pages
  (`site/r/`); the desktop app runs newer code from the user's update folder (`desktop/src/main/boot.ts`).
- **Architecture, low:** several files sit at the 500-line cap (`tr_nearby.h`, `gd_chat.c`, `site/index.html`); the next
  change there needs a split.
- **Tests, low:** `NearbyAutoTest` failed once by timing (see above); the slices saw the same kind of thing in
  `NearbyPairedTest`, `test_mdns` and `test_screen`.
- **Performance:** no issues found in the parts read.

## Decisions made (auto-proceed)

- Ran `test_mdns` alone with the command of `icm/_rules/11`, beside the plan's suite that leaves it out.
- Forced one real Android unit test run, since Gradle had nothing to redo.
- Fixed the white-space code case (one helper and one test line).

## By-hand checks still open

None of these has run. Gathered from `changes.md` (slices 1 to 18) and the spec's acceptance.

1. Two real devices meet over the Internet (R6), and on mobile data; calls on mobile data. Try this before the release (plan, Risks).
2. Desktop app: a real update brings the app along (`boot.cjs`); `release.yml`'s reordered desktop step has not run on CI.
3. Desktop window: light theme where it exists, keyboard walk, longest locale string (slices 1, 3, 5); screenshot of the clipboard row and tile (slice 8).
4. Android screens of the ways, the call and control buttons (slices 4, 5); no pictures of the first-start page and the card (slice 2).
5. Pixel 5: control of the own phone without a touch; whether `PROJECT_MEDIA` spares Android's question (if not, remove `VIDEO` and its text, as slice 6 says); pictures per second; both ways.
6. A friend's phone and a friend's row `Call` between two real devices (slice 7).
7. `Paste to clipboard` between real devices, and on a phone (slices 8, 9).
8. A code between two real devices: sent as a picture, loaded, pasted, opened as a link, shared to the phone, scanned (slices 10 to 12); `androidTest/QrPictureTest.kt` compiled, not run.
9. Profile pictures between real devices; crop gestures, encoding, rotation and notifications on a phone (slices 13 to 15).
10. Control link: `python3 .blocks/relay-check.py`, then Firefox and Chrome on a computer in the same network and on another one, a phone on mobile data, a touch screen; the notification question, Android's question, rotation, lock, a call during a link (slices 16, 17).
11. `site/` seen at 360 px and 1280 px after the 3.2.0 change.
12. `test_mdns` is left out of the `-j4` suite run, as the plan says (stage 04 also ran it alone in its own network namespace: passed; this is not a by-hand check).

## Verdict

pass — recorded in `check.md`. The by-hand checks above are open and none of them ran.
