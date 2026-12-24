# Verification — Viewer control redesign and mobile virtual gamepad

Run slug: `control-center-gamepad` · Plan: `icm/specs/02-plan/output/master-plan.md`
Independent review of `aaaca89..HEAD`. No source file was changed by this stage.

## Commands run

| Command | Result |
|---|---|
| `node --experimental-default-type=module --test tests/*.test.mjs` | pass, 65/65 |
| `python3 tests/web_smoke.py` (alone) | pass on the first run, 0 console/page/HTTP errors |
| `python3 scripts/minify-web.py --check web` | pass, 32 JS files |
| Slice 1 `dataSaver` grep | only the legacy read and the expected parameter lines |
| Linux Full build, `ctest -E '^test_mdns$'`, isolated `test_mdns` | pass, no warnings, 22/22 + 1/1 |
| Linux Headless build, same tests | pass, no warnings, 22/22 + 1/1 |
| `env -u LD_PRELOAD ldd linux/build-headless/ghostdesk-cli` GUI grep | 0 |
| `./scripts/build-local-deb.sh` inside `unshare -rmn` (private `/tmp`, dummy interface) | pass, 23/23; both 1.4.2 debs list the udev rule |
| Android `testDebugUnitTest assembleDebug` | BUILD SUCCESSFUL, 11/11; all tasks were up to date (cached results) |
| `.blocks/web-shots.py`, 13 states at 320x640, 412x915, 844x390, 1280x800 | overflow 0 everywhere; small targets only the four key bar arrows at 320 px (38-39x44) |
| `python3 -I icm/_tools/links.py` | pass, 0 broken |
| `python3 -I icm/_tools/check_caps.py` | pass, 0 violations |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | fail, 1 violation: the run is not archived (expected while this stage fails) |

## Defects

No path was found that leaves a key, mouse button or controller button pressed for good.

| # | Severity | Where | Failure scenario |
|---|---|---|---|
| D1 | Medium, breaks requirement 22 | `web/style.css:108,218,223,234,341,361,395,409,413,541,902,909,964,988,1008,1032` | Display panel rows, transfer queue, drop zone, update dialog and Advanced readings use 10.5, 11, 11.5, 12.5, 13 and 13.5 px literals instead of the 12/14/16 scale in `tokens.css`. `web/controls.css:36` also adds a 20 px literal. |
| D2 | Medium, breaks requirement 13 | `web/dock-menu.js:135,142`; `web/i18n/*.json` | `toolbar.clipboard` and `toolbar.sendFile` are in none of the eight locales (gap predates the run, but the rewritten menu now uses them), so a French user sees "Clipboard" and "Send file" in the `⋯` menu. |
| D3 | Low, requirement 13 | `web/gamepad-view.js:37-39`; `web/panel-stream.js:113-119,151,186,219` | Generic mouse buttons are announced as literal "Mouse 1/2/3". The moved Advanced readings ("Host Encoder", "Waiting for media…", "dropped") stay English. |
| D4 | Medium | `web/gamepad.js:173` (`startEditing`), `web/gamepad.css:16-18,197` | On the connection screen (dock and Controller button visible), Controller, Edit layout hides the dock and also hides the editor bar. Reproduced headless: toolbar `hidden`, bar `hidden`, editing `true`. With a host that never connects there is no visible Cancel or Save and no dock; only the connection card remains. |
| D5 | Low, requirement 21 | `web/gamepad.js:231-266` | The permission notice offers only "Copy command"; the command is never shown. If both clipboard methods fail the button does nothing and the user cannot read the command. The plan specified the button only. |
| D6 | Low, requirement 20 | `web/gamepad-model.js:119-126`, `web/gamepad-view.js` (`buildStick`) | In Generic, double-tap on a stick holds L3/R3 (haptic, highlight) but there is no mapping for them, so nothing is sent and they cannot be remapped. |
| D7 | Low | `web/gamepad-edit.js:252-277`, `android/.../ViewerActivity.kt:147` | Android Back never reaches `popstate` (the activity does not call `goBack`), so Back does not cancel editing as plan slice 8 step 4 says; a second Back closes the viewer. |
| D8 | Low | `linux/src/host/tr_host_media.c:200`, `linux/src/input/tr_gamepad.c` | If pad creation fails (four pads already exist, or an ioctl fails) nothing is logged or returned; the menu shows the preset active and no input arrives. Reconnects before stale sessions are reaped can reach the limit. |
| D9 | Low | `web/session-controls.js` (`savedQuality`), `web/ghostdesk-ui.js` | The connection controls are rebuilt every 5 s even while hidden during streaming, rewriting `localStorage` each time; an unlock error message can vanish within 5 s. |
| D10 | Low | `web/i18n.js`, `web/i18n/*.json` | Unused keys remain: `toolbar.stream`, `toolbar.streamTitle`, `panel.auto` ("Maxxing"), `panel.streamMode`, `panel.streamModeDesc`, `panel.virtualMouse`, `panel.off`. |

## Spec requirements not fully met

- 13: D2, D3.
- 20: stick clicks cannot be mapped (D6).
- 21: command is copyable, not shown (D5).
- 22: text scale not applied everywhere (D1).
- 23: key bar arrows are 38-39 px wide at 320 px (allowed by plan slice 4). Components resized down
  to 0.6 give targets of about 31 px.
- 1 (minor): the fps/ms pill has a `--bg-surface` resting background (`web/dock.css:133`) while the
  dock buttons are transparent.

All others (2-12, 14-19) were met in code and automated tests. Requirement 19 is unproven with Steam
or games.

## Context Sync

- [x] Module `CONTEXT.md` files updated (slice 10)
- [x] `AGENTS.md` routing: no module or route change
- [x] `icm/_rules/11-stack-adapters.md` updated
- [x] `icm/docs/features.md` and `history.md` updated
- [ ] Run archived and indexed (not done: this stage failed)

## Post-run repo status and audit

- **Repo status:** `main`, no source changes; only this stage's `04-verify/output/` files are new.
  No build output, package, log or `.env` file is tracked. Ignored `dist/` and `linux/build-*` were
  rebuilt.
- **Performance:** D9. `/api/status` opens `/dev/uinput` once per call (negligible). No unbounded
  queue or leak found; pad threads are joined on destroy.
- **Code architecture:** `web/i18n.js` gained a size-cap exception; menu keyboard handling is
  duplicated between `dock-menu.js` and `gamepad.js`; D8, D10. Pad locking is sound: the pad thread
  takes only `pad->mu`, so destroy can join it under `gamepad_mu`.
- **Security:** no issue requiring a change. Controller messages are accepted only on a session data
  channel and are length-checked and bounded; `innerHTML` receives only constants and allow-listed
  key codes; the unlock password is cleared before the request and not stored or logged; the udev
  command is a constant and the rule uses `uaccess`, never world-writable.
- **Limitation:** the 1 s missing-update release covers controllers only. A Generic key held when the
  network drops silently is released when the host detects the disconnect.

## Decisions made (auto-proceed)

- Quality defaults to Native when nothing was chosen, which is what the host already streamed.
- Generic centre, shoulder and D-pad defaults: Esc/Tab, Q/Shift, E/Ctrl, arrow keys.
- udev rule scope: `uaccess` on `/dev/uinput` for the active local user.
- Plan file lists were corrected in slices 3 and 8.
- The controller message sequence continues across connects.
- Commits went to `main` without pushing, because the owner asked for commits only.

## Not tested

- A real phone or the Android app on a device (touch, haptics, backgrounding, Back button).
- Steam and real games; controller identity and behaviour, including in a separate or screen-off session.
- Any distribution other than KDE neon, and a headless host without a login seat.
- An installed `.deb` (nothing was installed; the running GhostDesk was not touched).
- Real `/dev/uinput` in this review (slice 5 records a manual check).
- Windows build and host.

## Verdict

fail: spec requirements 22 and 13 are not met (D1, D2); see also D4. Recorded in `check.md`.
