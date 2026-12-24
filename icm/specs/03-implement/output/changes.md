# Changes

## Slice 1 — Single quality setting

- Files changed: `web/quality.js` (new), `web/app.js`, `web/session.js`, `web/panels.js`,
  `web/overlay.js`, `web/panel-stream.js`, `web/ghostdesk-ui.js`, `web/index.html`, `web/i18n.js`,
  `web/i18n/*.json` (8).
- Tests added: `tests/quality.test.mjs` (migration order, load/save, params, max size).
- Notes:
  - `ghostdesk-ui.js` passes the shown display's saved prefs to `loadQuality`. It runs before
    `selectDisplay`, so without them it would store `native` and lose a legacy Data Saver choice.
  - The diagnostics line is now `mode=<quality id>`.
  - The `dataSaver` grep also prints the two arguments passed to `resolveSlowConnectActions`
    (`web/session.js`, `web/overlay.js`).
  - `I18N_VERSION` updated to `05c7383ce4e6` (reported by `scripts/minify-web.py --check web`; the web
    smoke test does not check it).
  - The web smoke presentation watchdog check is flaky before and after this slice: on identical
    exports, HEAD failed 2 of 14 runs and this slice 3 of 14.

## Slice 2 — Control Center page

- Files changed: `web/session-controls.js`, `web/control-center.js`, `web/controls.css` (new),
  `web/ghostdesk-ui.js`, `web/panel-stream.js`, `web/panels.js`, `web/app.js`, `web/index.html`,
  `web/i18n.js`, `web/i18n/*.json` (8), `tests/web_smoke.py`, `tests/e2e/smoke/web_harness.py`.
- Tests added: `tests/control-center.test.mjs` (locale keys, pointer mode round-trip).
- Deviations:
  - `web/i18n.js` passed 500 lines with the new keys, so it now declares a `cap-exception`.
  - Extra exports: `switchRow` (`session-controls.js`) and `pointerStateFor` (`control-center.js`).
  - The Input section is hidden when it has no rows (desktop viewer on a Linux host).
- Notes:
  - `dock-menu.js` still looks up the removed buttons and skips those rows until slice 3.
  - The diagnostics reading labels and "Waiting for media…" were untranslated before and still are.
  - For slice 4: the connection card sits off centre at 412 px wide (unchanged by this slice).
  - To check: `scripts/minify-web.py` deletes every non-`app.js` script when esbuild is present, while
    `index.html` still loads `ghostdesk-ui.js`. Not reproduced here (no esbuild). Control Center fetches
    status when opened, so it does not depend on that script.

- Orchestrator follow-up (small fix): `web/app.js` now imports `ghostdesk-ui.js` and `web/index.html` no longer loads it
  separately, so the esbuild bundle in `scripts/minify-web.py` includes it.

## Slice 3 — Dock, menu, and HUD

- Files changed: `web/dock.css` (new), `web/tokens.css`, `web/style.css`, `web/theme.css`,
  `web/dock-menu.js`, `web/overlay.js`, `web/index.html`, `web/i18n.js`, `web/i18n/*.json`.
- Tests added: `tests/hud.test.mjs`.
- Deviations: step 6 asks to remove the `cursor-near` JavaScript, which lives in
  `web/input-touch.js` (`updateHudAvoidance`, `clearHudAvoidance`, `hudRect`) and is called from
  `web/input.js`. Neither file is listed, so both are untouched. The CSS rule is gone, so the code has
  no visible effect. The slice stays unchecked until that removal is approved.

- Orchestrator follow-up: the plan omitted `web/input-touch.js` and `web/input.js` from Slice 3. Both were added to its
  table and the HUD avoidance code was removed as step 6 requires.

## Slice 4 — Spacing on remaining screens

- Files changed: `web/surfaces.css` (new), `web/style.css`, `web/theme.css`, `web/index.html`
  (stylesheet link), `web/mobile-ui.js` (key bar height fallbacks; the inset already used the measured
  height).
- Connection card centred and scrollable below the dock, two columns in short landscape; mouse controls
  hidden while it shows. Key bar wraps below 360px. Unused `gd*`, `wol*` and `panelActionBtn` rules
  removed.
- Tests added: none (CSS only).
- Deviations: none. No inline `style` attributes existed in `index.html`, so none were moved. Screens
  outside web-shots were checked with a temporary copy of the script outside the repository.

## Slice 5 — Host virtual controller

- Files changed: `linux/src/input/tr_gamepad.{h,c}` (new), `linux/src/host/tr_host_internal.h`,
  `tr_host_offer.c`, `tr_host_media.c`, `tr_host_status.c`, `linux/CMakeLists.txt`,
  `linux/packaging/60-ghostdesk-uinput.rules` (new), `linux/packaging/deb/build-deb.sh`.
- Tests added: `linux/tests/test_gamepad.c`; gamepad cases in `test_host_media_wire.c` (create, update and
  destroy stubbed with linker `--wrap`).
- Manual check: both pad types on real `/dev/uinput` had `ID_INPUT_JOYSTICK=1` and the right IDs, reported
  press, release and stick, released a held button after 1.00 s, and disappeared on destroy.
- Deviations: none in source. Verification environment: see `check.md`.
- Incident: a scratch heredoc closed early and ran the three new `postinst` commands as the normal user.
  `udevadm control --reload` and `trigger` were refused; `modprobe uinput` had nothing to load.

- Orchestrator checks: `test_gamepad` clean under address and undefined-behaviour sanitizers; 12 real create, update and
  destroy cycles clean under the thread sanitizer; no controller left behind.

## Slice 6 — Gamepad model and wire format

- Files changed: `web/gamepad-model.js`, `web/gamepad-wire.js` (new), `web/input.js` (`keyHold`,
  `keyRelease`), `web/session.js` (`gamepadChannels`), `web/index.html` (preloads).
- Tests added: `tests/gamepad.test.mjs`.
- Choices the plan left open: D-pad and right-stick mapping ids are `dpadUp`/`Down`/`Left`/`Right` and
  `rightUp`/`Down`/`Left`/`Right`; sender state uses wire units (int16 sticks, 0-255 triggers); the 100 ms
  resend uses the reliable channel; `createGamepadSender` also takes optional `setTimer`/`clearTimer`.
- Deviations: none.

- Orchestrator follow-up: the sequence now continues across connects. Restarting at 1 let a late message from the previous
  controller make the host drop the next controller's updates. Encoder output was also decoded by the real host C code.

## Slice 7 — Gamepad play mode

- Files changed: `web/gamepad.js`, `web/gamepad-view.js`, `web/gamepad.css` (new), `web/app.js`,
  `web/dock-menu.js`, `web/index.html` (also links `gamepad.css` and preloads both modules), `web/i18n.js`,
  `web/i18n/*.json`, `tests/web_smoke.py` (hidden-button assertion).
- Tests added: `tests/gamepad-ui.test.mjs`.
- Choices the plan left open: Edit layout stays hidden until `gamepad.setLayoutEditor(open)` is called; the
  Keyboard item uses the existing `toolbar.keys` label; new sessions are picked up through the session's
  display-change handler factory in `app.js`; below 360px the dock tightens its gaps, from `gamepad.css`.
- Deviations: none.

- Orchestrator follow-up: `.blocks/web-shots.py` now keeps the connection card hidden. Its mock host never connects, so the
  card reappeared mid-shot and hid the controls. It also gained `gamepad-playstation` and `gamepad-generic` states.

## Slice 8 — Gamepad editing and mapping

- Files changed: `web/gamepad-edit.js` (new), `web/gamepad-mapping.js` (new), `web/gamepad.js`,
  `web/gamepad.css`, `web/control-center.js`, `web/i18n.js`, `web/i18n/*.json`, `web/index.html`
  (two modulepreload links only). `web/app.js` and `web/panels.js` were not needed.
- Tests added: `tests/gamepad-edit.test.mjs`.
- Choices the plan left open: `gamepad.js` opens the editor itself, so the unused `setLayoutEditor` hook is
  gone; Control Center computes availability from `gamepadAvailability` and tells the pad about new keys
  with a `ghostdesk:gamepad-mapping` event; a component dropped or loaded under the edit bar is moved just
  below it (saved only on Save); a panel, the connection screen or a language change cancels editing.
- Deviation (open): `tests/gamepad-ui.test.mjs` asserts exactly 15 `gp.` keys. The 25 keys this slice
  requires make it 40, and that file is not in the slice's table, so it was not edited.

- Orchestrator follow-up: `tests/gamepad-ui.test.mjs` hard-coded 15 `gp.` keys. It now requires at least 40 and still checks
  each one in every locale. The file was added to the slice table.

## Slice 9 — Android app bridge

- Files changed: `android/.../ui/viewer/ViewerHaptics.kt` (new), `ViewerClipboardBridge.kt`
  (`gamepadSupported`, `vibrate`), `AndroidManifest.xml` (`VIBRATE`).
- Tests added: `android/app/src/test/java/com/ghostdesk/android/ViewerHapticsTest.kt`.
- Note: `Context.VIBRATOR_SERVICE` raises a deprecation warning; it is used because minSdk is 26.
- Deviations: none. Not installed on a device.

## Slice 10 — Documentation and full verification

- Files changed: `icm/docs/features.md`, `icm/docs/history.md`, `web/CONTEXT.md`, `linux/CONTEXT.md`,
  `android/CONTEXT.md`, `tests/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`, `.blocks/INDEX.md`,
  `.blocks/web-shots.py`.
- Tests added: none.
- Deviations: `.blocks/web-shots.py` is not in the slice's table; its four states for removed screens
  (`stream`, `settings`, `settings-session`, `settings-stream`) and the example that named one were
  removed, as approved by the orchestrator. In `features.md`, stale `web/ghostdesk-ui.js` owners of the
  session, unlock and Issue Info entries were also corrected.
- Not tested: Steam and real games, a real phone, any Linux distribution other than KDE neon.
- Known: `test_mdns` fails while GhostDesk runs on the same machine and passes in an isolated network
  namespace; `scripts/build-local-deb.sh` stops at that test for the same reason (not run in this slice).
  The web smoke presentation watchdog check is intermittent and predates this work (passed on this run).

## Slice 11 — Gamepad defects from verification

- Files changed: `web/gamepad.js`, `web/gamepad.css`, `web/gamepad-view.js`, `web/gamepad-model.js`,
  `web/gamepad-mapping.js`, `web/i18n.js`, `web/i18n/*.json`, `ViewerActivity.kt`, `linux/src/host/tr_host_media.c`.
- Tests added: unmapped `l3`/`r3` with old stored mapping; Generic L3 press and release; `Edit layout`
  disabled while connecting and `__ghostdeskBack`; localized mouse names.
- Deviations: none. `tests/gamepad-edit.test.mjs` needed no change.
- Not tested: Android Back and the app on a device; the new host log line with a failing pad creation.

- Orchestrator follow-up (Slice 11): Android Back falls back to press-twice-to-leave when the page does not answer within
  500 ms, so a frozen page cannot disable it.

## Slice 12 — Text, language, and repaint defects

- Files changed: `web/style.css`, `web/theme.css`, `web/controls.css`, `web/gamepad.css`, `web/dock.css`,
  `web/panel-stream.js`, `web/session-controls.js`, `web/ghostdesk-ui.js`, `web/i18n.js`, `web/i18n/*.json`.
- Tests added: locale key parity in both directions; `tests/type-scale.test.mjs`; an unlock error survives a
  repaint until success and the password is not kept.
- Visual fixes found in screenshots: the unlock row wraps so the password placeholder is not clipped at
  320 px; German `quality.saver` shortened to "Datensparen" to fit its button.
- Deviations: none. Both visual fixes are inside listed files.

- Orchestrator follow-up (Slice 12, small fix): translations never loaded. `web/i18n.js` fetched them from a GitHub address
  that returns 404, and `scripts/minify-web.py` removed `i18n/` from packages. Packs now ship with the viewer and load from
  `/i18n/` on the host, with a test. Served correctly by the real Linux static file code; the Windows package was not checked.

## Slice 13 — Spacing scale and small leftovers

- Files changed: `web/style.css`, `web/controls.css`, `web/surfaces.css`, `web/gamepad.css`,
  `web/panel-stream.js`, `web/session-controls.js`, `web/i18n.js`, `web/i18n/*.json`,
  `android/.../ui/viewer/ViewerActivity.kt`, `tests/type-scale.test.mjs`, `tests/control-center.test.mjs`.
  `tokens.css`, `theme.css` and `dock.css` already complied.
- Tests added: every spacing px literal in `web/*.css` is marked `/* optical */`; an unlocked status
  clears the unlock field and removes the box.
- N3: `renderConnectionControls` removes unlock boxes on both surfaces, so `control-center.js` was not
  touched; checked in headless Chrome with a focused field on each.
- `.ccBtn` side padding is `--space-3` (12 px, as N1 and slice 4 item 3 ask), not `--space-4` as the
  literal 14 px would map.
- Mouse control gap, padding and wheel margin are kept as marked artwork positions.
- N2: the link's touch area overlaps the card's own padding, so the card grows 2-3 px.
- Japanese session modes are now "使用中", "画面オフ", "新規".
- Not tested: Android Back on a device.
