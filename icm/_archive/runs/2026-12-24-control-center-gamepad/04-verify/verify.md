# Verification — Viewer control redesign and mobile virtual gamepad (third and closing run)

Run slug: `control-center-gamepad` · Plan: `02-plan/master-plan.md` (of this run)
Independent review of `aaaca89..53e0858`, with `99c6cdf..53e0858` (Slice 13) read line by line.
No source file was changed by this stage.

## History of the three runs

| Run | Range | Verdict | Defects |
|---|---|---|---|
| 1 | `aaaca89..` slice 10 | fail (requirements 13, 22) | D1 text sizes off the scale; D2 two menu strings untranslated; D3 English mouse names and readings; D4 editor hid itself and the dock on the connection screen; D5 udev command never shown; D6 stick presses unmappable; D7 Android Back did not cancel editing; D8 failed pad creation was silent; D9 repaint and storage churn every 5 s; D10 unused strings |
| 2 | `aaaca89..ecec879` | fail (requirement 22) | N1 spacing off the scale; N2 project link 17 px high; N3 stale unlock box; N4 outdated translations; N5 Japanese mode label wrap; N6 slow Back answer counted twice; remainder of D3 (`Direct`) |
| 3 | `aaaca89..53e0858` | pass | V1, minor (below) |

Slices 11 and 12 answered run 1; slice 13 answered run 2.

## Second-run defects

| # | Outcome | Proof |
|---|---|---|
| N1 | Fixed | Source scan of `web/*.css`: every px literal left in `padding`, `margin` and `gap` is marked `/* optical */`. Computed styles over all 13 states at 320x640 show only those literals, `calc()` results, `auto` margins and a browser default on the invisible 1 px keyboard input. `tests/type-scale.test.mjs` guards it. |
| N2 | Fixed | At 320x640 touch the link is 221x44 px, hit-testable across its height; the card grows 2.6 px. |
| N3 | Fixed | Headless: password field focused and filled, host then reports unlocked: no unlock box remains on the connection card or Control Center and the field was emptied. Unit test too. |
| N4 | Fixed | `ai.copied` and `panel.relayFixAction` updated in all eight locales; `panel.relayFixCopied` already matched. |
| N5 | Fixed | Japanese session mode labels each render on one line at 320 px. |
| N6 | Fixed in code | `ViewerActivity.kt:166-169` resets `lastBackMs` on a late `true`. Android build passes; not run on a device. |
| D3 | Fixed | `web/panel-stream.js:9` uses `t('read.direct')`, present in `EN_DICT` and all eight packs. |

## Commands run

| Command | Result |
|---|---|
| `node --experimental-default-type=module --test tests/*.test.mjs` | pass, 75/75 |
| `python3 tests/web_smoke.py` (alone) | pass on the first run, 0 console/page/HTTP errors |
| `python3 scripts/minify-web.py --check web` | pass, 32 JS files |
| `./scripts/build-local-deb.sh` inside `unshare -rmn` (private `/tmp`, dummy interface) | pass, ctest 23/23, both 1.4.2 debs built, each with eight language packs and the udev rule. A first attempt with `CTEST_PARALLEL_LEVEL=3`, set by the verifier, failed `test_mdns` (22/23): parallel tests answered each other's mDNS queries. The serial run, as the script is normally run, passed. |
| `ctest -E '^test_mdns$'` and isolated `test_mdns`, on `build-full` and `build-headless` | pass, 22/22 + 1/1 each |
| `env -u LD_PRELOAD ldd linux/build-headless/ghostdesk-cli` GUI grep | 0 |
| Android `testDebugUnitTest assembleDebug --rerun-tasks` | BUILD SUCCESSFUL, 11/11 tests, 42 tasks executed |
| `.blocks/web-shots.py`, 13 states at 320x640, 412x915, 844x390, 1280x800 | overflow 0 everywhere; small targets only the four key bar arrows at 320 px (39-40 px wide, accepted). Images viewed. |
| `python3 -I icm/_tools/links.py` | pass, 0 broken |
| `python3 -I icm/_tools/check_caps.py` | pass, 0 violations |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | 1 violation before archiving (the active run); re-run after archiving |

## Spec requirements

Requirements 1-23 are met in code, automated tests and screenshots, with these limits:

- 19: the pads are declared as `045e:028e` and `054c:09cc` (`linux/src/input/tr_gamepad.c`), but
  nothing is proven with Steam or a real game. Only the owner can test that from a phone.
- 23: key bar arrows are under 44 px wide at 320 px, and the user can shrink controls in the layout
  editor. Both accepted.
- N6 (Android Back) and haptics are proven by code and unit tests only.

## Open minor defect (does not block)

| # | Severity | Where | Failure scenario |
|---|---|---|---|
| V1 | Low | `web/transfer.js:693` (paste surface, unchanged by this run) with the new editor bar | The user taps Clipboard, the host cannot be sent the phone clipboard so the paste box opens, and the user then opens Controller, Edit layout without closing it. The box sits over the editor bar and hides Reset, Cancel and Save until its close button is tapped. Seen once in a 412x915 screenshot run; the timing did not reproduce in later probes. No input is sent or held and nothing is lost. |

## Known limits

- A controller that fails to be created is logged on the host but not shown on the phone.
- The 1 s missing-update release covers controllers only. A Generic key held when the network drops
  silently is released when the host detects the disconnect.
- OTA updates cannot install the udev rule; the app shows the command instead.
- Virtual Xbox and PlayStation pads are Linux-only. No rumble, gyro, touchpad or relative mouse look.
- Games that read PlayStation pads through `hidraw` will not see the virtual one.

## Context Sync

- [x] Module `CONTEXT.md` files updated (slices 10 and 12)
- [x] `AGENTS.md` routing: no module or route change
- [x] `icm/_rules/11-stack-adapters.md` updated
- [x] `icm/docs/features.md` and `history.md` updated
- [x] Run archived to `icm/_archive/runs/2026-12-24-control-center-gamepad/` and indexed

## Post-run repo status and audit

- **Repo status:** `main`, ahead of `origin/main` by 17, clean at the start; this stage changes only
  `icm/` (verification records and the archive move), left uncommitted. Rebuilt `dist/` and
  `linux/build-*` are ignored. No package, APK, log or `.env` file is tracked. The running GhostDesk
  service was not touched and nothing was installed.
- **Performance:** no issues found. Removing stale unlock boxes is one small DOM query per status
  change. The eight language packs add about 90 KB to packages; one is fetched per non-English viewer.
- **Code architecture:** low. `web/i18n.js` holds a size-cap exception; menu keyboard handling is
  duplicated between `web/dock-menu.js` and `web/gamepad.js`; `renderConnectionControls`
  (`web/session-controls.js`) also removes Control Center's unlock box, so that behaviour depends on
  the connection card's status listener; no test covers a failed pad creation.
- **Security:** no issue requiring a change. Controller messages are accepted only on a session data
  channel and are length-checked and bounded; `/i18n/` goes through the traversal-checked static
  handler and packs are applied as text; the unlock password is cleared before the request and when
  the desktop unlocks, and is not stored; the udev rule uses `uaccess`, never world-writable.

## Decisions made (auto-proceed)

- Quality defaults to Native when nothing was chosen, which is what the host already streamed.
- Generic centre, shoulder and D-pad defaults: Esc/Tab, Q/Shift, E/Ctrl, arrow keys.
- udev rule scope: `uaccess` on `/dev/uinput` for the active local user.
- Plan file lists were corrected in slices 3 and 8.
- The controller message sequence continues across connects.
- Translations are served by the host with the viewer, not fetched from GitHub.
- Commits went to `main` without pushing, because the owner asked for commits only.

## Not tested

- A real phone or the Android app on a device (touch, haptics, backgrounding, Back button).
- Steam and real games; controller identity and behaviour.
- Distributions other than KDE neon, and a headless host without a login seat.
- An installed `.deb` or an applied OTA update.
- The Windows package, build and host.
- Real `/dev/uinput` in this review (slice 5 records a manual check).

## Verdict

pass — recorded in `check.md`.
