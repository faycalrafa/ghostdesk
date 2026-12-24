# Master plan — Viewer control redesign and mobile virtual gamepad

- Run slug: `control-center-gamepad`
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: approved 2026-12-24 by owner (auto-proceed; commit to main)

## Goal

Replace the overlapping settings surfaces with one Control Center, put connection stats in one
place, apply one spacing system to every viewer screen, and add an Android-only virtual gamepad
that a Linux host exposes as a real Xbox or PlayStation controller.

## Inputs read

- `web/CONTEXT.md`, `linux/CONTEXT.md`, `android/CONTEXT.md`, `tests/CONTEXT.md`
- `icm/_rules/02-auto-plan.md`, `07-file-size-and-boundaries.md`, `10-i18n-and-accessibility.md`,
  `11-stack-adapters.md`
- `web/`: `index.html`, `tokens.css`, `theme.css`, `style.css`, `app.js`, `panels.js`,
  `panel-stream.js`, `ghostdesk-ui.js`, `dock-menu.js`, `overlay.js`, `session.js`, `mobile-ui.js`,
  `input.js`, `input-sender.js`, `display-mode.js`, `i18n.js`
- `linux/`: `CMakeLists.txt`, `src/host/tr_host_media.c`, `tr_host_offer.c`, `tr_host_sessions.c`,
  `tr_host_status.c`, `tr_host_internal.h`, `src/session/tr_game_presets.c`,
  `tests/test_host_media_wire.c`, `packaging/deb/build-deb.sh`
- `android/`: `ViewerActivity.kt`, `ViewerClipboardBridge.kt`, `AndroidManifest.xml`

## Audit findings (rendered at 320, 412, 844×390, 1280 px)

- Buttons use 30, 31, 34, 38, and 40 px heights; every touch control in the dock, dialogs, and key
  bar is under 44 px.
- Surfaces use four widths on one phone: menu 280, panels 368, settings 388, connection card 380 px.
- The HUD overlaps the on-screen mouse. The GPU driver chip overflows its card and scrolls the page.
- Buttons inside cards inherit a larger font than their labels. `Turn Screen Off` and `Wake Screen`
  are both shown whatever the state.
- Panels show a white focus ring around the whole dialog when they open.
- The connection card shows 720p60 as selected when nothing is stored, but the offer then sends no
  preset, so the host streams Native.

## Conventions for every slice

- **Node tests:** `node --experimental-default-type=module --test tests/*.test.mjs`. This is the CI
  command; the form in `icm/_rules/11` fails on Node 20.18 and slice 10 corrects it.
- **Web smoke:** `python3 tests/web_smoke.py`. Pass: last line starts `web_smoke.py: PASS`.
- **Linux tests:** `ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'` and
  `unshare -rn sh -c 'ip link set lo up; ip link set lo multicast on; ip route add 224.0.0.0/4 dev lo; ctest --test-dir linux/build-full -R "^test_mdns$" --output-on-failure'`.
  `test_mdns` needs isolation because the GhostDesk running on this machine answers its query.
- **Screenshots:** `python3 .blocks/web-shots.py --out <dir> --sizes <one size> --states <names>`, one
  process per size, run in parallel. It prints JSON with `overflow` and `small` (touch targets under
  44 px) per screen. Use a directory outside the repository.
- **Strings:** every visible string or `aria-label` uses `t(key)`. Add the English text to `EN_DICT`
  in `web/i18n.js` and a real translation, not an English copy, to all eight `web/i18n/*.json`. Then
  run the web smoke test; if it reports an `I18N_VERSION` mismatch, copy the expected hash it prints
  into `I18N_VERSION`.
- **Context Sync:** slice 10 updates the documentation for every slice.
- **New modules:** add a `<link rel="modulepreload">` in `web/index.html`. New files stay ≤ 500 lines.
- **Rollback:** the orchestrator commits each passed slice to `main`, so the tree is clean when a slice
  starts. To roll back an uncommitted slice, run `git checkout HEAD -- <path>` for the tracked paths in
  its table and delete the files it created.
- **Executors do not commit or push.** Do not restart or reinstall the GhostDesk service.

## Slice checklist

- [x] Slice 1 — Single quality setting
- [x] Slice 2 — Control Center page
- [x] Slice 3 — Dock, menu, and HUD
- [x] Slice 4 — Spacing on remaining screens
- [x] Slice 5 — Host virtual controller
- [x] Slice 6 — Gamepad model and wire format
- [x] Slice 7 — Gamepad play mode
- [x] Slice 8 — Gamepad editing and mapping
- [x] Slice 9 — Android app bridge
- [x] Slice 10 — Documentation and full verification
- [x] Slice 11 — Gamepad defects from verification
- [x] Slice 12 — Text, language, and repaint defects
- [ ] Slice 13 — Spacing scale and small leftovers

## Slice 1 — Single quality setting

| Path | Action | Symbols |
|---|---|---|
| `web/quality.js` | create | `QUALITY_IDS`, `migrateQuality`, `loadQuality`, `saveQuality`, `qualityParams`, `qualityMaxSize` |
| `web/app.js` | edit | `DEFAULTS`, `streamMode`, `viewerHzReady`, `refreshBadges`, `selectDisplay`, `dataSaverButton` handler |
| `web/session.js` | edit | offer construction (`dataSaver`, `ghostdesk.preset`), slow-connect call |
| `web/panels.js` | edit | `setDataSaver` → `setQuality` |
| `web/overlay.js` | edit | weak-network toast, diagnostics line, slow-connect call |
| `web/panel-stream.js` | edit | mode row |
| `web/ghostdesk-ui.js` | edit | `PRESET_KEY`, `getSavedPreset`, `setSavedPreset` |
| `web/index.html`, `web/i18n.js`, `web/i18n/*.json` | edit | preload, new keys |
| `tests/quality.test.mjs` | create | tests |

1. Create `web/quality.js` with no DOM access at import time. `QUALITY_IDS = ['native',
   'game_720p60', 'game_720p30', 'saver']`. `qualityParams(id)` returns `{ fps, maxBitrateMbps,
   maxLong, maxShort }`: native all `null`; `game_720p60` 60, 7, 1280, 720; `game_720p30` 30, 4,
   1280, 720; `saver` 30, 2.5, 1280, 720. An unknown id returns native's values.
2. `migrateQuality({ stored, legacyPreset, savedPrefs })` returns the first match: valid `stored`;
   `'saver'` if `savedPrefs?.dataSaver === true`; valid `legacyPreset`; otherwise `'native'`.
   `loadQuality(savedPrefs)` reads `localStorage` keys `ghostdesk.quality` and `ghostdesk.preset`,
   calls `migrateQuality`, writes `ghostdesk.quality`, removes `ghostdesk.preset`, and returns the
   id. `saveQuality(id)` ignores ids outside `QUALITY_IDS`. Wrap storage access in `try/catch`.
3. `qualityMaxSize(id, nativeSize, display)` returns `nativeSize` for native. Otherwise it returns
   1280×720, or 720×1280 when the display's pixel height exceeds its width, with each side capped to
   `nativeSize` when that is not null.
4. In `app.js` delete `dataSaver` from `DEFAULTS` and set `prefs.quality = loadQuality(saved)` in
   `selectDisplay` in place of the `saved.dataSaver` block. `streamMode(p)` returns `fps` as the
   lower of the preset fps and the highest `availableFps()` tier, or that tier for native, and
   `maxBitrateMbps` from `qualityParams`. Only native upgrades in `viewerHzReady`.
   `refreshBadges` labels `#qualityButton` with `t('quality.' + prefs.quality)`. The
   `dataSaverButton` handler sets quality to `saver` through `saveQuality`.
5. Everywhere `resolveOfferMaxSize(touchViewer, display, Boolean(prefs.dataSaver))` is called, use
   `qualityMaxSize(prefs.quality, resolveOfferMaxSize(touchViewer, display, false), display)`. In
   `session.js` send `request.preset = prefs.quality`, send `maxBitrateMbps` when it is not null, and
   set `fastStart` for every quality except native. Replace each other `prefs.dataSaver` read in
   `session.js` and `overlay.js` with `prefs.quality === 'saver'`.
6. Rename `setDataSaver(enabled)` to `setQuality(id)` in `panels.js`, its return object, and the
   caller in `overlay.js` (`setQuality('saver')`). It saves the id, updates `prefs.fps`, then keeps the
   existing live-update branches: Linux posts to `/stream`; other hosts reconnect when the maximum
   size changes. In `ghostdesk-ui.js` use `loadQuality`/`saveQuality`, and dispatch
   `new CustomEvent('ghostdesk:quality', { detail: id })` on `window` when a preset is chosen;
   `panels.js` listens and calls `setQuality`. Remove the "Reconnect stream to apply" message.

New keys: `quality.native` Native, `quality.game_720p60` 720p · 60 fps, `quality.game_720p30`
720p · 30 fps, `quality.saver` Data Saver.

**Do not touch:** `linux/`, `windows/`, codec and HDR logic.
**Boundaries:** `quality.js` imports nothing.
**Tests:** each migration order, invalid stored value, params for all ids, portrait and capped sizes.
**Verify:** node tests report 0 failures; web smoke passes;
`grep -rn "dataSaver\b" web/*.js | grep -v "showDataSaver\|conn\.\|panel\.dataSaver"` prints nothing
except the legacy read in `web/quality.js` and the parameters in `web/overlay.js`
`resolveSlowConnectActions` and `web/display-mode.js` `resolveOfferMaxSize`.
**Rollback:** restore this slice's paths as described in Conventions.

## Slice 2 — Control Center page

| Path | Action | Symbols |
|---|---|---|
| `web/session-controls.js` | create | `h`, `getStatus`, `fetchStatus`, `onStatusChange`, `buildSessionSection`, `buildHostSection`, `buildUnlockBox`, `renderConnectionControls` |
| `web/control-center.js` | create | `renderControlCenter` |
| `web/controls.css` | create | `.cc*` rules |
| `web/ghostdesk-ui.js` | edit | reduce to start-up wiring |
| `web/panel-stream.js` | edit | `renderStreamPanel` → `renderStreamSection` |
| `web/panels.js` | edit | `openPanel`, new `openControlCenter` |
| `web/app.js` | edit | pointer mode functions, `installPanels` arguments |
| `web/index.html` | edit | remove `#gdDialog`, `#qualityButton`, `#gdScreenBtn`, `#gdSettingsBtn`; add `#controlCenterButton` |
| `web/i18n.js`, `web/i18n/*.json` | edit | `cc.*` keys |
| `tests/web_smoke.py`, `tests/e2e/smoke/web_harness.py`, `tests/control-center.test.mjs` | edit / create | selectors, tests |

1. Move the status polling, mode, power, unlock, code, update, and About logic from
   `ghostdesk-ui.js` to `session-controls.js` with the same API calls. Status changes notify
   `onStatusChange` listeners. The unlock password is cleared from the input before the request, as
   today, and is never logged or stored.
2. `renderControlCenter({ content, deps })` appends a header (title and a 44 px close button), then
   four `<section class="ccSection">` with an `<h3>`: Session, Stream, Input, Host. It returns
   `{ dispose }`. With no `prefs` or display it renders only Session and Host.
3. **Session:** session mode segmented control and its description; one row labelled Physical screen
   with a `role="switch"` button whose `aria-checked` is `screenPower !== 'off'`; the unlock box when
   `screenLocked`; End isolated session when `isolatedRunning`. **Host:** session code with Show/Hide
   and Copy, automatic updates checkbox, Check/Install update button, wakeable peers moved from
   `panel-stream.js`, version (omit the row when the status has none), licence, and repository link.
4. **Stream:** quality as a two-column segmented control calling `setQuality`, one description line
   with size, fps, and bitrate, Stats HUD switch, then collapsed `<details>` Advanced with codec, HDR,
   encoder backend, GPU, codecs, and the existing readings. `renderStreamSection` keeps its stats
   subscription and `dispose`; remove its mode, HUD, virtual mouse, Ctrl+Alt+Del, swap, and wakeable
   rows. **Input:** pointer mode, Swap Ctrl/Cmd when `canSwapCtrlCmd` is true, and Send Ctrl+Alt+Del on
   Windows hosts.
5. Pointer mode is `buttons`, `trackpad`, or `direct`. In `app.js` add `getPointerMode()` and
   `setPointerMode(mode)`, mapping to the stored values: `buttons` = `prefs.touch 'mouse'` and
   `hideVirtualMouse` false; `trackpad` = `'mouse'` and true; `direct` = `'direct'` with
   `hideVirtualMouse` unchanged. Show it only when `touchViewer`. The dock Mouse button keeps toggling
   `prefs.touch`, which returns to the last trackpad mode.
6. In `panels.js` give `openPanel` a fourth argument `{ requireDisplay = true } = {}`;
   `openControlCenter` passes `false` and kind `control`. On a status change, rebuild only the Session
   and Host sections, and skip the rebuild while focus is in an input inside them. Every opened panel
   focuses its first heading (`tabindex="-1"`), so no ring surrounds the dialog. Update smoke
   selectors from `#qualityButton` to `#controlCenterButton`, remove the `qualBlocked` assertion, and
   assert instead that Control Center opens without a display and shows two sections.

Layout rules in `controls.css`: section gap 24 px; heading to content 8 px; rows at least 44 px high
with 12 px between label and control; labels 14 px, descriptions 12 px muted; controls right-aligned to
one edge. Long values use `overflow-wrap: anywhere` in a stacked label/value row, never a `nowrap`
chip. The dialog is `min(440px, 100vw - 24px)` wide and scrolls vertically only.

New keys: `cc.title` Control Center, `cc.close` Close, `cc.session` Session, `cc.stream` Stream,
`cc.input` Input, `cc.host` Host, `cc.mode` Session mode, `cc.modeOpen` Open, `cc.modeOpenDesc` Control
the active desktop, `cc.modeOff` Screen off, `cc.modeOffDesc` Use a virtual display with the monitor
off, `cc.modeNew` New session, `cc.modeNewDesc` Start a separate desktop, `cc.screen` Physical screen,
`cc.screenDesc` Turn the host monitor off for privacy, `cc.endIsolated` End separate session,
`cc.failed` The host could not make this change, `cc.locked` Session locked, `cc.lockedDesc` Enter your
Linux password to unlock this desktop, `cc.password` Linux account password, `cc.unlock` Unlock,
`cc.unlockFailed` Could not unlock, `cc.quality` Quality, `cc.nativeDesc` Full desktop resolution,
`cc.encoder` Encoder, `cc.gpu` GPU, `cc.codecs` Codecs, `cc.pointer` Pointer, `cc.pointerButtons`
Trackpad and buttons, `cc.pointerTrackpad` Trackpad, `cc.pointerDirect` Direct touch, `cc.code` Session
code, `cc.show` Show, `cc.hide` Hide, `cc.copy` Copy, `cc.copied` Copied, `cc.updates` Updates,
`cc.autoUpdate` Update automatically, `cc.check` Check for updates, `cc.checking` Checking…,
`cc.upToDate` Up to date, `cc.available` Version {version} is available, `cc.install` Install update,
`cc.restart` Restart to apply, `cc.version` Version, `cc.licence` Licence.

**Do not touch:** `#gdIssueDialog`, `#updateButton`, the display panel, host APIs.
**Boundaries:** `session-controls.js` imports `api.js`, `i18n.js`, and `quality.js`;
`control-center.js` imports `session-controls.js`, `panel-stream.js`, and `i18n.js`.
**Tests:** `control-center.test.mjs` checks every `cc.` and `quality.` key exists and is non-empty in
all eight locale files, and that the pointer mode mapping round-trips (export the pure
`pointerModeFrom(touch, hidden)` from `control-center.js`).
**Verify:** node tests and web smoke pass; screenshots of `connection,control` at 320x640, 412x915,
844x390, and 1280x800 report `overflow: 0`, and `control` reports `small: 0` at the touch sizes. View
the 412x915 and 1280x800 images.
**Rollback:** restore this slice's paths as described in Conventions.

## Slice 3 — Dock, menu, and HUD

| Path | Action | Symbols |
|---|---|---|
| `web/tokens.css` | edit | new size tokens |
| `web/dock.css` | create | dock, menu, HUD, reveal handle |
| `web/style.css`, `web/theme.css` | edit | delete the rules moved to `dock.css` |
| `web/dock-menu.js` | edit | `renderItems`, focus handling |
| `web/overlay.js` | edit | `refreshHud`, `updateTopDockStats` |
| `web/input-touch.js`, `web/input.js` | edit | remove `updateHudAvoidance` and `clearHudAvoidance` (step 6; files added after execution) |
| `web/index.html`, `web/i18n.js`, `web/i18n/*.json` | edit | stylesheet link, keys |
| `tests/hud.test.mjs` | create | tests |

1. Add tokens to `:root`: `--space-1` 4px, `--space-2` 8px, `--space-3` 12px, `--space-4` 16px,
   `--space-6` 24px, `--control-h` 32px, `--text-sm` 12px, `--text-md` 14px, `--text-lg` 16px,
   `--status-warn` #E2AA60, `--dock-top` `max(12px, env(safe-area-inset-top))`, `--hud-h` 28px. Under
   `(any-pointer: coarse)` set `--control-h` to 44px.
2. Move every `#toolbar`, `.toolbarStats`, `.dockMore*`, `#statsHud`, `.hudDot`, and `#revealBar` rule
   from `style.css` and `theme.css` into `dock.css`, loaded after `theme.css`, merged so each selector
   appears once per media query. Dock padding and gaps are 4 px, radius `--radius-card`. All dock
   buttons are `--control-h` square, or that height with 12 px side padding when labelled. The stats
   pill has the same height and radius and no border.
3. Resting dock buttons are transparent. Pressed and expanded buttons use `--bg-active` with
   `--text-primary`; add a 2 px `--text-primary` underline inside pressed toggles so state is not colour
   alone. Remove blue fills, `backdrop-filter`, and every dot or button glow. Dots use `--status-ok`,
   `--status-warn`, and `--status-err`.
4. `renderItems` produces Display, Sound, Clipboard, Send file, a divider, and Control Center (meta: the
   selected quality), then Full screen and Update host under today's conditions. Delete Stream &
   quality, Physical screen, and Session & settings. Labels use `t()`. Rows are 44 px with 12 px side
   padding. Opening focuses the first item; Up, Down, Home, and End move focus; Escape and selection
   return focus to `#dockMoreButton`.
5. Export the pure `hudState(hudOn)` from `overlay.js`, returning `{ showHud: hudOn, showPill: !hudOn }`.
   `refreshHud` applies it: toggles class `hud-on` on `#viewer`, and `hidden` on `#statsHud`,
   `#toolbarStats`, and `.revealStats`. The collapsed handle keeps its shape when its text is hidden.
6. `#statsHud` is centred at `--dock-top`, height `--hud-h`, `max-width: calc(100vw - 24px)`,
   single-line with ellipsis. With `hud-on`, `#toolbar` and `#revealBar` move down by
   `calc(var(--hud-h) + var(--space-2))`, and so do `.dockMoreMenu` and `dialog`, whose normal top is
   dock bottom plus 8 px. Remove the `cursor-near` rule and its JavaScript.

New keys: `dock.more` More controls, `dock.muted` Muted, `dock.updateHost` Update host.

**Do not touch:** auto-hide timing, pin storage, sampling logic, weak-network detection.
**Boundaries:** `dock.css` uses only `tokens.css` variables; `style.css` keeps its cap exception.
**Tests:** `hudState` for both values; pill and HUD are never both shown.
**Verify:** node tests and web smoke pass; screenshots of `dock,menu,hud` at all four sizes report
`overflow: 0`, and `small: 0` for `menu` at touch sizes; in `hud-412x915.png` the HUD is above the dock
and fps/ms appears once.
**Rollback:** restore this slice's paths as described in Conventions.

## Slice 4 — Spacing on remaining screens

| Path | Action | Selectors |
|---|---|---|
| `web/surfaces.css` | create | shared surface, row, and control rules |
| `web/style.css`, `web/theme.css` | edit | connection card, dialogs, display panel, segmented, toasts, queue, key bar, mouse dock |
| `web/index.html` | edit | stylesheet link; move the inline `style` attributes in slice 2 files to classes |
| `web/mobile-ui.js` | edit | key bar inset only |

1. `surfaces.css` loads after `theme.css` and defines one treatment for `dialog`, `.connectionCard`,
   `#transferQueue`, `#transferToast`, and `.dropZone`: `--bg-elevated`, hairline border,
   `--radius-card`, padding `--space-4`, no blur, no inner highlight. Delete the older declarations it
   replaces instead of adding `!important`.
2. All of those surfaces are `min(440px, 100vw - 24px)` wide on phones and share one left and right edge.
3. Buttons, selects, and text inputs in them are `--control-h` high with `--text-md` text, 12 px side
   padding, and 8 px between neighbours. One `.segmented, .gdSegmented` rule replaces both variants.
4. Connection card: 16 px between groups and 8 px from label to control. Project and repository links
   wrap instead of touching at 320 px. The spinner uses neutral tokens, not a blue disc.
5. Display panel rows are 44 px or more with 8 px gaps, and Add virtual display aligns with the row
   text. The transfer queue and toast keep 12 px from the screen edge, the dock, and the mouse controls.
6. Key bar keys are 44 px high with 6 px gaps, 8 px outer padding, and safe-area padding. Update the
   inset passed to `zoom.setKeyboardInset` to the measured height. The keyboard button is 44 px,
   vertically centred on the mouse controls, and 12 px away from them.

**Do not touch:** mouse control artwork, gesture code, drag-and-drop behaviour, any string.
**Boundaries:** CSS uses only `tokens.css` variables.
**Verify:** web smoke passes; screenshots of
`connection,dock,menu,display,control,clipboard,hud,keybar` at all four sizes report `overflow: 0`
everywhere and `small: 0` at touch sizes, except key bar arrow keys, which may be 36 px wide at 320 px.
View every 412x915 and 844x390 image and check edges, gaps, and clipping.
**Rollback:** restore this slice's paths as described in Conventions.

## Slice 5 — Host virtual controller

| Path | Action | Symbols |
|---|---|---|
| `linux/src/input/tr_gamepad.h`, `tr_gamepad.c` | create | API below |
| `linux/src/host/tr_host_internal.h` | edit | `tr_session_t`: `gamepad`, `gamepad_seq`, `gamepad_mu` |
| `linux/src/host/tr_host_offer.c` | edit | mutex init beside `media_mu` |
| `linux/src/host/tr_host_media.c` | edit | message handler, `on_rtc_disconnected`, `tr_host_teardown_session_resources` |
| `linux/src/host/tr_host_status.c` | edit | `gamepad` object after `encoderVendor` |
| `linux/CMakeLists.txt` | edit | `TR_LINUX_SOURCES`, new `test_gamepad`, stubs |
| `linux/tests/test_gamepad.c`, `linux/tests/test_host_media_wire.c` | create / edit | tests |
| `linux/packaging/60-ghostdesk-uinput.rules`, `linux/packaging/deb/build-deb.sh` | create / edit | rule, `postinst` |

1. `tr_gamepad.h` declares `gd_gamepad_type_t` (`GD_GAMEPAD_XBOX = 1`, `GD_GAMEPAD_PLAYSTATION = 2`);
   `gd_gamepad_state_t { uint16_t buttons; int16_t lx, ly, rx, ry; uint8_t lt, rt; }`;
   `bool gd_gamepad_decode(const uint8_t *data, size_t len, uint32_t *seq, gd_gamepad_state_t *out)`;
   `bool gd_gamepad_seq_newer(uint32_t seq, uint32_t last)`;
   `size_t gd_gamepad_events(type, const state *prev, const state *next, struct input_event *out, size_t cap)`;
   `gd_gamepad_t *gd_gamepad_create(type)`; `void gd_gamepad_update(pad, const state *)`;
   `void gd_gamepad_destroy(pad)`; `const char *gd_gamepad_unavailable_reason(void)`.
2. Messages, little-endian: connect `[0x20, type]`, length 2; state length 17: `0x21`, `u32 seq` at 1,
   `u16 buttons` at 5, `i16 lx, ly, rx, ry` at 7, 9, 11, 13, `u8 lt, rt` at 15, 16; disconnect `[0x22]`,
   length 1. Positive Y is down. Button bits 0–14: south, east, west, north, L1, R1, select, start,
   guide, L3, R3, up, down, left, right. Bit 15 is masked off. Any other length or type is ignored.
3. Xbox: name `Microsoft X-Box 360 pad`, `BUS_USB`, `045e:028e`, version `0x0110`; west is `BTN_X`
   (0x133), north is `BTN_Y` (0x134); sticks `ABS_X/Y/RX/RY` −32768…32767, fuzz 16, flat 128; triggers
   `ABS_Z/RZ` 0…255. PlayStation: `Sony Interactive Entertainment Wireless Controller`, `054c:09cc`,
   version `0x8111`; west is `BTN_WEST` (0x134), north is `BTN_NORTH` (0x133); sticks 0…255 converted as
   `(v + 32768) >> 8`; triggers 0…255 plus `BTN_TL2`/`BTN_TR2` while non-zero. Both: `BTN_SOUTH`,
   `BTN_EAST`, `BTN_TL`, `BTN_TR`, `BTN_SELECT`, `BTN_START`, `BTN_MODE`, `BTN_THUMBL`, `BTN_THUMBR`,
   and `ABS_HAT0X/Y` −1…1, with opposite directions cancelling to 0. Emit only changes, then one
   `SYN_REPORT`.
4. `create` opens `/dev/uinput` with `O_WRONLY | O_NONBLOCK | O_CLOEXEC` and returns `NULL` on failure
   or when an atomic count already shows four pads. Each pad has one thread that writes a neutral state
   when a non-neutral state has had no update for 1000 ms. `destroy` writes neutral, stops the thread,
   issues `UI_DEV_DESTROY`, closes the descriptor, and lowers the count. The unavailable reason is
   `NULL`, `"missing"` for `ENOENT`/`ENODEV`, or `"permission"` for `EACCES`/`EPERM`.
5. In the message handler, under `gamepad_mu`: connect destroys any existing pad, resets
   `gamepad_seq` to 0, and creates one unless `tearing_down`; state is dropped without a pad or when
   `gd_gamepad_seq_newer` is false; disconnect destroys the pad. `gd_gamepad_seq_newer` accepts anything
   when `last` is 0 and otherwise compares by signed 32-bit difference. `on_rtc_disconnected` destroys
   the pad before its `tearing_down` return. Teardown destroys it after `tailrtc_destroy`, then
   destroys the mutex. Status writes `"gamepad": {"available": bool, "reason": "" | "missing" | "permission"}`.
6. The rules file contains one line:
   `KERNEL=="uinput", SUBSYSTEM=="misc", TAG+="uaccess", OPTIONS+="static_node=uinput"`. Install it as
   `/usr/lib/udev/rules.d/60-ghostdesk-uinput.rules` in both variants. `postinst configure` runs
   `modprobe uinput`, `udevadm control --reload`, and
   `udevadm trigger --sysname-match=uinput`, each guarded by `command -v` and `|| true`.

**Do not touch:** existing message codes, keyboard and pointer input, `windows/`, `tailrtc/`.
**Boundaries:** `tr_gamepad.c` includes only libc, `linux/uinput.h`, and its header; no GUI libraries.
Expected size under 350 lines; `tr_host_media.c` stays under 500.
**Tests:** `test_gamepad` covers decoding, wrong lengths, bit 15, sequence wrap, both button maps, axis
extremes and centre, cancelling directions, and change-only output, without opening `uinput`.
`test_host_media_wire` stubs create, update, and destroy, and covers connect, stale state, reconnect,
unknown type, and disconnect.
**Verify:** build both variants with the commands in `icm/_rules/11`; Linux tests pass;
`ldd linux/build-headless/ghostdesk-cli | grep -ciE 'cairo|pango|gtk|Qt'` prints 0;
`./scripts/build-local-deb.sh` succeeds and `dpkg-deb -c dist/ghostdesk_*.deb` lists the rule.
**Rollback:** restore this slice's paths as described in Conventions.

## Slice 6 — Gamepad model and wire format

| Path | Action | Symbols |
|---|---|---|
| `web/gamepad-model.js` | create | layouts, storage, geometry, default mapping |
| `web/gamepad-wire.js` | create | `encodeConnect`, `encodeState`, `encodeDisconnect`, `createGamepadSender` |
| `web/input.js` | edit | returned object: `keyHold(code)`, `keyRelease(code)` |
| `web/session.js` | edit | `session.gamepadChannels = { channel, mouseChannel }` |
| `web/index.html`, `tests/gamepad.test.mjs` | edit / create | preload, tests |

1. `gamepad-model.js` has no DOM access at import time. `PRESETS = ['xbox', 'playstation', 'generic']`;
   `COMPONENTS` lists id and base size in px: `leftStick` 132×132, `rightStick` 132×132, `dpad` 128×128,
   `face` 148×148, `centre` 112×44, `leftShoulder` 64×104, `rightShoulder` 64×104.
2. `defaultLayout(preset, orientation)` returns `{ id: { x, y, scale, visible } }`, with `x` and `y` the
   centre as a fraction of the safe area. Landscape: leftStick .13 .70 1; face .87 .70 1; centre .5 .92
   .9; leftShoulder .07 .24 1; rightShoulder .93 .24 1; dpad .33 .78 .8; rightStick .67 .78 .8.
   Portrait: leftStick .22 .80 1; face .76 .80 1; centre .5 .95 .9; leftShoulder .12 .40 1;
   rightShoulder .88 .40 1; dpad .22 .58 .8; rightStick .76 .58 .8. All are visible, except
   `rightStick` in `generic`.
3. `componentRect(id, item, area)` returns a pixel rect clamped inside `area`. `loadLayout(preset,
   orientation)` and `saveLayout` use key `ghostdesk.gamepad.layout.v1.<preset>.<orientation>`. Loading
   validates each item: finite `x`, `y` in 0…1, `scale` in 0.6…1.8, boolean `visible`; an invalid or
   missing item takes its default. `resetLayout` removes the key.
4. `DEFAULT_MAPPING`: up `KeyW`, down `KeyS`, left `KeyA`, right `KeyD`, south `Space`, east `Mouse2`, west
   `Mouse0`, north `Enter`, select `Escape`, start `Tab`, l1 `KeyQ`, l2 `ShiftLeft`, r1 `KeyE`, r2
   `ControlLeft`, dpad `ArrowUp`, `ArrowDown`, `ArrowLeft`, `ArrowRight`, and right stick `''`.
   `loadMapping`, `saveMapping`, and `resetMapping` use `ghostdesk.gamepad.mapping.v1` and accept only
   listed control ids and codes from the exported `MAPPABLE_CODES` (letters, digits, F1–F12, arrows,
   Space, Enter, Escape, Tab, Backspace, Shift, Control, Alt, `Mouse0`, `Mouse1`, `Mouse2`, and `''`).
   `stickDirections(x, y, threshold = 0.35)` returns the held directions in eight sectors.
5. `gamepad-wire.js` encodes exactly the slice 5 format. `createGamepadSender({ channel, mouseChannel,
   now })` has `connect(type)`, `update(state)`, `disconnect()`, and `neutral()`. The sequence starts
   at 1 per sender and continues across connects; use one sender per session. Send on `channel` when buttons or triggers change, or when a stick returns to centre.
   Send other stick changes on `mouseChannel` when open, otherwise on `channel`, at most every 8 ms with
   the newest value kept. While the state is not neutral, resend every 100 ms. Closed channels are
   ignored without throwing.
6. In `input.js`, `keyHold(code)` calls `emitKey('down', code)` and `keyRelease(code)` calls
   `emitKey('up', code)`.

**Do not touch:** `web/input-sender.js`, existing pointer pacing.
**Boundaries:** both new modules import nothing.
**Tests:** exact bytes for each message; reliable versus unreliable choice; resend and stop at neutral;
default components do not overlap each other or the dock area (300×56 px at top centre, 12 px down) at
640×360, 844×390, 320×640, and 412×915; corrupt storage; mapping validation; eight directions.
**Verify:** node tests and web smoke pass.
**Rollback:** restore this slice's paths as described in Conventions.

## Slice 7 — Gamepad play mode

| Path | Action | Symbols |
|---|---|---|
| `web/gamepad.js` | create | `installGamepad` |
| `web/gamepad-view.js` | create | component rendering and touch handling |
| `web/gamepad.css` | create | `#gamepadLayer`, `#gamepadMenu`, `.gp*` |
| `web/app.js`, `web/dock-menu.js` | edit | install, availability, Keyboard menu item |
| `web/index.html` | edit | `#gamepadButton` after `#mouseButton`, `#gamepadLayer`, `#gamepadMenu` |
| `web/i18n.js`, `web/i18n/*.json`, `tests/gamepad-ui.test.mjs` | edit / create | `gp.*` keys, tests |

1. Export the pure `gamepadAvailability({ bridge, host })`. It returns `{ button: false }` unless
   `bridge?.gamepadSupported?.() === true` and either `host.gamepad` is an object or
   `host.platform === 'windows'`. Otherwise it returns `button: true`, `controllers:
   host.gamepad?.available === true`, and `reason: host.gamepad?.reason ?? ''`. Recalculate it whenever
   the host status is loaded.
2. `#gamepadButton` opens `#gamepadMenu`, which uses the dock menu styles and keyboard behaviour, with
   Xbox, PlayStation, and Generic (`data-preset`, `role="menuitemradio"`), Edit layout
   (`data-action="edit"`), and Turn off when active. When `controllers` is false, Xbox and PlayStation
   are disabled, and for reason `permission` or `missing` the menu shows `gp.permission` with a Copy
   command button. The command is this constant in `gamepad.js`, never host text:
   `echo 'KERNEL=="uinput", SUBSYSTEM=="misc", TAG+="uaccess", OPTIONS+="static_node=uinput"' | sudo tee /etc/udev/rules.d/60-ghostdesk-uinput.rules && sudo modprobe uinput && sudo udevadm control --reload && sudo udevadm trigger --sysname-match=uinput`.
   On Windows hosts show only Generic.
3. `#gamepadLayer` fills the safe area below the dock's stacking level with `pointer-events: none`;
   only components receive touches and they stop propagation, so other touches reach the desktop. Face
   buttons read A/B/X/Y for Xbox, cross/circle/square/triangle SVGs for PlayStation, and the mapped key
   for Generic. Components use a translucent neutral fill and a hairline border; the pressed state is
   brighter, without glow.
4. Each control captures its pointer. Sticks report −1…1 from their centre, clamped to the circle; a
   second tap within 300 ms holds L3 or R3 until release. The D-pad supports diagonals. A finger sliding
   between face buttons changes the pressed button. Triggers send 255 while held.
   `bridge.vibrate?.(8)` runs on each new press.
5. Xbox and PlayStation use one `createGamepadSender` per session, kept across preset changes. Generic calls `input.keyHold`/`keyRelease` for keys and
   `input.mouseButtonDown`/`mouseButtonUp` for `Mouse0…2`; two controls mapped to one code release it
   only when both are up. Call one `releaseEverything()` on `visibilitychange`, `blur`, `pagehide`,
   orientation change, preset change, panel or menu opening, soft keyboard opening, and turning off. On a
   new session, connect again after its reliable channel opens.
6. While active, set `gamepad-on` on `body`: hide `#mouseDock` and `#dockKeyboard`, set
   `aria-pressed="true"` on the button, and add a Keyboard item to the `⋯` menu that calls the existing
   keyboard toggle. Remember the last preset, but always start turned off.

New keys: `gp.button` Controller, `gp.xbox` Xbox, `gp.playstation` PlayStation, `gp.generic` Generic,
`gp.edit` Edit layout, `gp.off` Turn off, `gp.permission` The host needs permission to create
controllers. Run this command on it once., `gp.copyCommand` Copy command, and `gp.leftStick`,
`gp.rightStick`, `gp.dpad`, `gp.face`, `gp.centre`, `gp.leftShoulder`, `gp.rightShoulder` named Left
stick, Right stick, D-pad, Face buttons, Centre buttons, Left shoulder, Right shoulder.

**Do not touch:** `web/input-touch.js`, zoom gestures, host code.
**Boundaries:** `gamepad-view.js` imports `gamepad-model.js` and `i18n.js`; `gamepad.js` may also import
`gamepad-wire.js`.
**Tests:** availability for a browser, old host, Linux with and without permission, and Windows; shared
key release; every `gp.` key in every locale.
**Verify:** node tests and web smoke pass; screenshots of `gamepad-menu,gamepad` at 320x640, 412x915, and
844x390 report `overflow: 0` and show no overlapping components. In a page without `GhostDeskAndroid`,
`#gamepadButton` is hidden; assert this in `tests/web_smoke.py`.
**Rollback:** restore this slice's paths as described in Conventions.

## Slice 8 — Gamepad editing and mapping

| Path | Action | Symbols |
|---|---|---|
| `web/gamepad-edit.js` | create | `openGamepadEditor` |
| `web/gamepad-mapping.js` | create | `renderMappingSection` |
| `web/gamepad.js`, `web/gamepad.css`, `web/control-center.js` | edit | entry points, styles |
| `web/i18n.js`, `web/i18n/*.json`, `tests/gamepad-edit.test.mjs`, `tests/gamepad-ui.test.mjs` | edit / create | keys, tests, `gp.` key count (last file added after execution) |

1. Edit mode calls `releaseEverything()`, sends the controller disconnect, and stops all game input. It
   copies the current layout and adds a dashed outline and name to every component, with hidden ones at
   30% opacity. If no preset is active it edits the last one used, or Xbox.
2. Dragging moves a whole component, snapped to an 8 px grid and clamped with `componentRect`. Tapping
   selects it. Arrow keys move the selection 8 px.
3. A bar at the top centre, below the HUD, holds the selected component's name, Smaller, Larger (steps of
   0.1), Show/Hide, Reset, Cancel, and Save, each at least 44 px. It wraps to two rows at 320 px. Hide the
   dock while editing.
4. Save stores the current preset and orientation, leaves edit mode, and restores the previous on/off
   state. Cancel and Android's `popstate` discard changes. Reset restores defaults in the working copy
   and is final only after Save. Rotating with unsaved changes keeps them in memory for the old
   orientation and loads the other one; Save stores every orientation that changed.
5. `renderMappingSection(parent)` adds a collapsed Generic controller keys group to Control Center's
   Input section when `gamepadAvailability` shows the button. Each control has a labelled select of
   `MAPPABLE_CODES`, and one button restores the defaults. Changes apply at once.

New keys: `gp.smaller` Smaller, `gp.larger` Larger, `gp.show` Show, `gp.hide` Hide, `gp.reset` Reset,
`gp.cancel` Cancel, `gp.save` Save, `gp.mapping` Generic controller keys, `gp.mappingReset` Restore default
keys, `gp.none` None, `gp.mouseLeft` Left click, `gp.mouseMiddle` Middle click, `gp.mouseRight` Right
click, `gp.up` Up, `gp.down` Down, `gp.left` Left, `gp.right` Right, `gp.bottomButton` Bottom button,
`gp.rightButton` Right button, `gp.leftButton` Left button, `gp.topButton` Top button, `gp.select` Left
centre button, `gp.start` Right centre button, `gp.bumper` Bumper, `gp.trigger` Trigger.

**Do not touch:** wire format, host code, single-button positions.
**Boundaries:** `gamepad-edit.js` imports `gamepad-model.js` and `i18n.js`; keep drag math in exported pure
functions `snap` and `moveItem`.
**Tests:** snapping, clamping, scale limits, reset then cancel, saving both orientations.
**Verify:** node tests and web smoke pass; screenshots of `gamepad-edit,control` at 320x640, 412x915, and
844x390 report `overflow: 0` and `small: 0`.
**Rollback:** restore this slice's paths as described in Conventions.

## Slice 9 — Android app bridge

| Path | Action | Symbols |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerHaptics.kt` | create | `ViewerHaptics` |
| `android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerClipboardBridge.kt` | edit | two bridge methods |
| `android/app/src/main/AndroidManifest.xml` | edit | `VIBRATE` permission |
| `android/app/src/test/java/com/ghostdesk/android/ViewerHapticsTest.kt` | create | tests |

1. `ViewerHaptics(context)` has `vibrate(ms: Int)` using `VibrationEffect.createOneShot` with default
   amplitude and catches `RuntimeException`. Its companion has `clampMs(ms: Int): Long`, limited to 1…50.
2. Add `@JavascriptInterface fun gamepadSupported(): Boolean = true` and
   `@JavascriptInterface fun vibrate(ms: Int)` to the bridge.
3. Add `<uses-permission android:name="android.permission.VIBRATE" />`.

**Do not touch:** authentication, clipboard methods, WebView settings, app version.
**Tests:** `clampMs` for −1, 0, 8, 50, and 5000.
**Verify:** the Android command in `icm/_rules/11` ends with `BUILD SUCCESSFUL`.
**Rollback:** restore this slice's paths as described in Conventions.

## Slice 10 — Documentation and full verification

| Path | Action | Sections |
|---|---|---|
| `icm/docs/features.md` | edit | dock, quality, and mouse rows; new Control Center and Virtual Gamepad entries |
| `icm/docs/history.md` | edit | new top entry |
| `web/CONTEXT.md`, `linux/CONTEXT.md`, `android/CONTEXT.md`, `tests/CONTEXT.md` | edit | current file lists, new interfaces, test commands |
| `icm/_rules/11-stack-adapters.md` | edit | node test command, isolated `test_mdns` command, web layers, `gamepad` status field |
| `.blocks/INDEX.md` | edit | `web-shots` entry |

1. `web/CONTEXT.md` currently names files that do not exist (`base.css`, `viewer.css`, `panels.css`,
   `touch.css`, `panel-session.js`, `panel-settings.js`). Replace that list with the real modules and
   stylesheets, including those from this run.
2. The Virtual Gamepad entry states: Android app only, controller presets on Linux hosts only, the udev
   rule and what access it grants, no rumble, gyro, or touchpad, and no relative mouse look.
3. The history entry also records the `install.sh` fix and the paste-key smoke test fix.
4. Run every check below. Independent commands may run in parallel.

**Do not touch:** source code, `VERSION`, `site/`.
**Verify, all must pass:** node tests; web smoke; both Linux builds and test commands; the Android command;
all screenshot states at all four sizes with `overflow: 0`; `python3 -I icm/_tools/links.py`;
`python3 -I icm/_tools/check_caps.py`; `python3 -I icm/_tools/check_icm.py`.
**Rollback:** restore this slice's paths as described in Conventions.

## Slice 11 — Gamepad defects from verification

Fixes D3 (gamepad part), D4, D5, D6, D7, and D8 of `icm/specs/04-verify/output/verify.md`.

| Path | Action | Symbols |
|---|---|---|
| `web/gamepad.js`, `web/gamepad.css` | edit | `renderMenu`, `copyCommand`, `startEditing`, `installGamepad` |
| `web/gamepad-view.js`, `web/gamepad-model.js`, `web/gamepad-mapping.js` | edit | `KEY_LABELS`, `DEFAULT_MAPPING`, `GROUPS` |
| `web/i18n.js`, `web/i18n/*.json` | edit | `gp.press`, `gp.connectFirst`, `gp.copyFailed` |
| `tests/gamepad.test.mjs`, `tests/gamepad-ui.test.mjs`, `tests/gamepad-edit.test.mjs` | edit | tests |
| `android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerActivity.kt` | edit | `handleOnBackPressed` |
| `linux/src/host/tr_host_media.c` | edit | `on_gamepad_message` |

1. **D4:** while `#connection` is not hidden, `Edit layout` is disabled and shows the note
   `gp.connectFirst`. `startEditing` returns without changes in that state. The existing observer still
   cancels an open editor when the connection card appears, and the dock must be visible afterwards.
2. **D5:** the permission notice shows the full command in a selectable, wrapping monospace block above
   Copy command. The block is filled with `textContent`. When both copy methods fail, the button label
   changes to `gp.copyFailed`.
3. **D6:** add `l3` and `r3` to `DEFAULT_MAPPING` with `''`, and a Press row (`gp.press`) in the left and
   right stick groups. Stored mappings without them load the default. In Generic, a double tap on a
   stick whose press is unmapped gives no vibration and no pressed highlight.
4. **D3:** Generic mouse controls take their accessible names from `gp.mouseLeft`, `gp.mouseMiddle`, and
   `gp.mouseRight` at render time, not at import time.
5. **D7:** `installGamepad` sets `window.__ghostdeskBack`, which returns `true` after cancelling an open
   editor or closing the open controller menu, and `false` otherwise. `handleOnBackPressed` evaluates
   `!!(window.__ghostdeskBack && window.__ghostdeskBack())` in the WebView. On the result `"true"` it does
   nothing more; on any other result, or with no WebView or a page error showing, it runs today's
   press-twice-to-leave behaviour.
6. **D8:** when `gd_gamepad_create` returns `NULL`, print one line to `stderr` in the style of the
   file's neighbouring host messages, with the controller type and `gd_gamepad_unavailable_reason()` or
   `limit or device error`. Print no client data.

New keys: `gp.press` Press, `gp.connectFirst` Connect to a desktop to edit the layout., `gp.copyFailed`
Could not copy. Select the command above.

**Do not touch:** message format, layouts, authentication, app version.
**Tests:** `l3`/`r3` defaults and old stored mappings; Generic L3 sends its mapped key and releases it;
`Edit layout` disabled while connecting; localized mouse names.
**Verify:** node tests, web smoke, minify check, Android command, both Linux builds and test commands pass;
`gamepad-menu,gamepad-generic,gamepad-edit,control` at 320x640, 412x915, and 844x390 report `overflow: 0`
and `small: 0`; a headless run with `gamepad.available` false and reason `permission` shows the whole
command without overflow at 320 px.
**Rollback:** restore this slice's paths as described in Conventions.

## Slice 12 — Text, language, and repaint defects

Fixes D1, D2, D3 (readings part), D9, D10, and the pill background of requirement 1.

| Path | Action | Symbols |
|---|---|---|
| `web/style.css`, `web/theme.css`, `web/controls.css`, `web/gamepad.css`, `web/dock.css` | edit | `font-size` declarations, `.toolbarStats` background |
| `web/panel-stream.js` | edit | reading labels and waiting texts |
| `web/session-controls.js`, `web/ghostdesk-ui.js` | edit | `renderConnectionControls`, `buildUnlockBox`, `savedQuality`, polling |
| `web/i18n.js`, `web/i18n/*.json` | edit | missing, new, and unused keys |
| `tests/i18n.test.mjs`, `tests/control-center.test.mjs`, `tests/type-scale.test.mjs` | edit / create | tests |

1. **D1:** every `font-size` in `web/*.css` uses `--text-sm`, `--text-md`, or `--text-lg`: 13 px and
   below become `--text-sm`, 13.5 px and 14 px become `--text-md`, 15 px and above become `--text-lg`.
   Text inputs that are 16 px to stop mobile zoom stay at `--text-lg`. Fix any row that then clips or
   wraps badly. The `.toolbarStats` pill gets a transparent background.
2. **D2:** every key in `EN_DICT` exists in all eight locales with a real translation. Extend
   `tests/i18n.test.mjs` to require it.
3. **D3:** reading labels, waiting texts, and `dropped` use `t()` with new `read.*` keys: `read.encoder`
   Host encoder, `read.decoder` Browser decoder, `read.connection` Connection, `read.waitMedia` Waiting
   for media…, `read.waitEncoder` Waiting for encoder…, `read.waitNetwork` Waiting for network…,
   `read.dropped` dropped {n}.
4. **D9:** remove the unconditional repaint after each poll; repaint on status, language, and quality
   changes only, and not while `#connection` is hidden, then once when it is shown. `savedQuality` must
   not write storage on a repaint. A failed unlock keeps its message until the next attempt or a
   successful unlock, across repaints in both the connection card and Control Center. The password is
   still cleared before the request and never kept.
5. **D10:** delete `EN_DICT` and locale keys that no file in `web/` uses, counting keys built from a
   prefix (`quality.`, `update.`, `gp.`, `cc.`) as used only when that exact key can be produced.

**Do not touch:** layout sizes other than text, status polling interval, host APIs.
**Tests:** locale parity in both directions; no literal `font-size` outside `tokens.css`; an unlock error
survives a repaint, and the password value does not.
**Verify:** node tests, web smoke, and minify check pass; every web-shots state at all four sizes reports
`overflow: 0` and no new small target; view the 412x915 and 1280x800 images of `display`, `control`,
`connection`, and `menu`, plus the transfer queue and a toast from a temporary script outside the
repository; view `menu` and `control` once in French and once in German at 320x640.
**Rollback:** restore this slice's paths as described in Conventions.

## Slice 13 — Spacing scale and small leftovers

Fixes N1–N6 and the rest of D3 in the second `icm/specs/04-verify/output/verify.md`.

| Path | Action | Symbols |
|---|---|---|
| `web/tokens.css`, `web/style.css`, `web/theme.css`, `web/controls.css`, `web/surfaces.css`, `web/dock.css`, `web/gamepad.css` | edit | `padding`, `margin`, `gap` declarations; `.gdAttributionLine a` |
| `web/panel-stream.js`, `web/session-controls.js` | edit | `formatNetworkPath`, `renderConnectionControls` |
| `web/i18n.js`, `web/i18n/*.json` | edit | `read.direct`, `ai.copied`, `panel.relayFixAction`, `panel.relayFixCopied`, Japanese session mode labels |
| `android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerActivity.kt` | edit | `handleOnBackPressed` |
| `tests/type-scale.test.mjs`, `tests/control-center.test.mjs` | edit | tests |

1. **N1:** every `padding`, `margin`, and `gap` in `web/*.css` uses 0, `auto`, a percentage, a `--space-*`
   token, or a `calc()` of those and other tokens. Map 1–5 px to `--space-1`, 6–9 px to `--space-2`,
   10–13 px to `--space-3`, 14–19 px to `--space-4`, and 20 px and above to `--space-6`. Allowed literals:
   1–2 px used for optical alignment or inside a control smaller than 24 px, and artwork positions of the
   mouse controls, cursors, switches, and gamepad components. Each allowed literal carries a
   `/* optical */` comment on its line. The key bar gap becomes `--space-1`; its keys stay 44 px high.
   The narrow-phone dock rule in `gamepad.css` keeps its 2 px values with that comment.
2. **N2:** the project link on the connection card has a 44 px high touch area on touch screens without
   making the card visibly taller than 24 px more.
3. **N3:** when the host reports the desktop unlocked, the unlock box is removed from the connection card
   and Control Center even if the password field has focus or text, and the field is cleared first.
4. **D3:** the Direct network path label uses `read.direct` (Direct). `DERP` stays as it is.
5. **N4, N5:** `ai.copied`, `panel.relayFixAction`, and `panel.relayFixCopied` match their current English
   meaning in all eight locales. Japanese session mode labels are short enough not to leave one
   character alone on a line at 320 px.
6. **N6:** if the page answers `true` after the 500 ms limit, `lastBackMs` returns to 0, so that press does
   not count toward leaving.

**Do not touch:** fonts, colours, component order, gesture code, host code.
**Tests:** a test reads every `web/*.css` and fails on a `padding`, `margin`, or `gap` literal in px that is
not 0 and has no `/* optical */` comment; an unlocked status removes the box and clears the field.
**Verify:** node tests, web smoke, minify check, and the Android command pass; every web-shots state at all
four sizes reports `overflow: 0` and no small target except key bar arrows at 320 px; view the 412x915,
844x390, and 1280x800 images of every state, plus the transfer queue, a toast, the update dialog, and the
unlock box from a temporary script, and `connection` and `control` in Japanese and French at 320x640.
**Rollback:** restore this slice's paths as described in Conventions.

## Manual acceptance (owner, on the phone)

These need a build installed on the host and the app, so they follow the gated step's local install:

- Steam and one SDL-based game identify the Xbox and PlayStation presets correctly.
- Stick, trigger, and face button work together, and nothing stays pressed after locking the phone.
- After disconnecting, no GhostDesk controller remains on the host.

## Final gated step (irreversible — fresh explicit approval required)

- [ ] Install the new `.deb` on this machine, and restart GhostDesk for manual acceptance.
- [ ] After acceptance: bump to `1.5.0`, push, tag, publish the release, update `site/`, and watch CI.

## Risks

- **Controller identity:** Linux accepts both emulated pads as joysticks on this machine, but Steam and
  game behaviour is untested. Games that read PlayStation pads through `hidraw` will not see it.
- **Input access:** the udev rule lets any program run by the active local user create input devices.
- **OTA hosts:** an OTA update cannot install the udev rule; the app shows the command instead.
- **CSS consolidation:** moving old rules can change desktop screens, so slices 3 and 4 check 1280 px too.
- **Quality migration:** users who never chose a preset keep Native, which is what they receive today,
  although the old card showed 720p60 as selected.
