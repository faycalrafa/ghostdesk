# Verification — Bluetooth controller support

Run slug: `bluetooth-controller` · Plan: `icm/specs/02-plan/output/master-plan.md`

## Commands run

| Command | Result |
|---|---|
| `node --experimental-default-type=module --test tests/*.test.mjs` | pass, 95 of 95 |
| `python3 tests/web_smoke.py` | pass, 0 console/page/HTTP errors |
| `./gradlew :app:testDebugUnitTest :app:assembleDebug :app:assembleRelease` | BUILD SUCCESSFUL (mostly up to date from slice 3) |
| `apksigner verify --print-certs` on the release APK | certificate matches `android/signing-cert.sha256` |
| Linux full build, then `ctest -E '^test_mdns$'` | pass, 23 of 23 |
| `test_mdns` in an isolated network namespace | pass, 1 of 1 |
| `python3 -I icm/_tools/links.py` | exit 0 |
| `python3 -I icm/_tools/check_caps.py` | exit 0 |
| `python3 -I icm/_tools/check_icm.py` | exit 1 before this file existed: "03-implement/04-verify output incomplete" |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | not run: the run is not archived |

## Blocking finding

**The layout editor breaks if the controller disconnects while it is open** (`web/gamepad.js:96-103`).
`onLost` calls `setActive(preset)`, whose `draw()` (line 181) replaces the editor's components with
plain ones. Nothing checks `editing`.

- To reproduce: use a physical controller, open the menu, choose Edit layout, then turn the controller off.
- Effect: components return to their saved places and cannot be selected or dragged. The edit bar stays.
  Unsaved changes are hidden but still in the draft, so Save would store a layout the user cannot see.
- Measured in headless Chrome at 844x390: editable components 7 before, 0 after; a drag moved the
  face buttons before and did nothing after. The same run without the disconnect kept working.
- Fix direction: while `editing`, only clear `usingPhysical` and show the message, and restore the
  on-screen controls when the editor closes. `stopEditing` does not set the `gamepad-on` class today,
  so it must do that too. Add a test for this case.

## Minor notes (from reading, not reproduced, not blocking)

- `ControllerState.kt:135`: only button changes are kept in the queue. A very quick trigger tap can be
  lost if the page is slow to answer, including on controllers whose triggers are plain buttons.
- `ViewerController.kt:50`: `ACTION_CANCEL` is ignored. If a stick is let go while the notification
  shade has focus, the page may ignore that stick's next tilt until it is centred again.
- `ViewerActivity.kt:222`: a button let go on the "Can't reach" screen is not seen, so its first press
  after a retry can be lost.
- `web/gamepad.js:96`: the menu is not redrawn on a disconnect, so if open it still says a controller is in use.

## Context Sync

- [x] `web/`, `android/` and `tests/` `CONTEXT.md`, `icm/docs/features.md` and `history.md` updated in slice 3
- [x] `AGENTS.md` and `icm/_rules/`: no change needed
- [ ] Site prepared for 1.6.0: not done because of the failure
- [ ] Run archived: not done because of the failure

## Repo status and audit

- **Repo status:** only this run's files, plus the unrelated nearby-sharing docs, which were left alone.
- **Performance:** no issues found. One script at a time, and waiting stick movement is replaced.
- **Code architecture:** the blocking finding above. The takeover, disconnect and editor logic in
  `gamepad.js` has no automated test; `tests/gamepad-physical.test.mjs` covers only the smaller module.
- **Security:** no issues found. No new route, permission or logged input; scripts contain only numbers.

## Not checked

- No real Bluetooth controller was tried, on the Pixel 5 or any other phone. Real delay is unknown.
- The final gated release step (commit, push, release, installs) is still to be done by the main session.

## Second round (main session, small fix under `icm/_rules/02-auto-plan.md` §5)

- **Blocking finding fixed:** a disconnect no longer redraws the layer while the editor is open, and
  closing the editor restores the on-screen controls through `setActive`.
- **All four minor notes fixed:** trigger taps are kept, `ACTION_CANCEL` centres the controller, the
  "Can't reach" screen clears what was held, and an open menu is redrawn on a disconnect.
- **New browser check** `tests/e2e/smoke/gamepad_checks.py`, part of `web_smoke.py`: takeover, disconnect,
  reconnect, turn off, choosing a type and the editor. It fails on the code before the fix and passes now.
- Results: JS 95 of 95, web smoke pass, Android 20 unit tests and release build pass, site prepared for
  1.6.0 and its release test passes. Linux C code has not changed since its 23 of 23.

## Decisions made

- "Go ahead" was taken as approval of the spec; the owner's auto-proceed instruction covers plan and release.
- The hand test with a real controller moved after the release, because nobody can do it now.

## Verdict

pass
