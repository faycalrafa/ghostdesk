# Verification — Viewer control redesign and mobile virtual gamepad (second run)

Run slug: `control-center-gamepad` · Plan: `icm/specs/02-plan/output/master-plan.md`
Independent review of `aaaca89..ecec879`. No source file was changed by this stage.

## Commands run

| Command | Result |
|---|---|
| `node --experimental-default-type=module --test tests/*.test.mjs` | pass, 73/73 |
| `python3 tests/web_smoke.py` (alone) | pass on the first run, 0 console/page/HTTP errors |
| `python3 scripts/minify-web.py --check web` | pass, 32 JS files |
| Slice 1 `dataSaver` grep | only the legacy read and the expected parameter lines |
| `./scripts/build-local-deb.sh` inside `unshare -rmn` (private `/tmp`, dummy interface) | pass, ctest 23/23, both 1.4.2 debs built |
| `ctest -E '^test_mdns$'` and isolated `test_mdns`, on `build-full` and `build-headless` | pass, 22/22 + 1/1 each |
| `env -u LD_PRELOAD ldd linux/build-headless/ghostdesk-cli` GUI grep | 0 |
| Android `testDebugUnitTest assembleDebug --rerun-tasks` | BUILD SUCCESSFUL, 11/11 tests, 42 tasks executed |
| `.blocks/web-shots.py`, 13 states at 320x640, 412x915, 844x390, 1280x800 | overflow 0 everywhere; small targets only the four key bar arrows at 320 px (accepted) |
| Scratchpad probes: en, fr, de, ja at 320x640; connection, menu, Control Center, controller menu and editor, key bar | overflow 0; same four arrows only |
| `python3 -I icm/_tools/links.py` | pass, 66 checked, 0 broken |
| `python3 -I icm/_tools/check_caps.py` | pass, 504 files, 0 violations |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | fail, 1 violation: the run is not archived (expected while this stage fails) |

## First-run defects

| # | Outcome | Proof |
|---|---|---|
| D1 | Fixed | No literal font size outside `tokens.css`; `tests/type-scale.test.mjs` passes. |
| D2 | Fixed | Key parity test passes; French and German menu screenshots show translated Clipboard and Send file. |
| D3 | Partly fixed | Mouse names and reading labels use `t()`; the connection path value `Direct` is still a literal (`web/panel-stream.js:9`). |
| D4 | Fixed | On the connection screen `Edit layout` is disabled and the note shows (headless probe); `startEditing` returns early (`web/gamepad.js:174`). |
| D5 | Fixed | The full command is shown in a wrapping block (screenshot); failed copy changes the label (`web/gamepad.js`, `copyCommand`). |
| D6 | Fixed | `l3`/`r3` are in `DEFAULT_MAPPING` and the mapping groups; unit tests cover old stored mappings and press/release. |
| D7 | Fixed (not on a device) | `ViewerActivity.kt:148-169` asks `window.__ghostdeskBack`; in headless Chrome it closed the menu and the open editor; Android build passes. |
| D8 | Partly fixed | The host now logs the failure (`linux/src/host/tr_host_media.c:201-205`). The viewer is still not told, so the preset looks active with no input. Plan slice 11 asked for the log only. |
| D9 | Fixed, one small remainder (N3) | The card is not repainted while hidden or after unchanged polls; `savedQuality` returns without writing; the unlock error survives repaint (unit test). |
| D10 | Fixed | Eight removed keys have no reference in `web/`, `linux/`, `windows/`, `android/`, `tests/` or `data-i18n` attributes; computed keys (`gp.`, `quality.`, `update.`) are unaffected. |

## Open defects

No path was found that leaves a key, mouse button or controller button pressed.

| # | Severity | Where | Failure scenario |
|---|---|---|---|
| N1 | Low, cosmetic, but breaks requirement 22 | `web/controls.css:111` (14px); `web/style.css:207,215,244` (10, 10, 6px), `334,339` (7px), `415` (6px), `483-484` (6, 9px), `564,750` (6px), `961` (7px), `1026-1027` (5, 4/9px) | Control Center and Unlock buttons, mouse controls, transfer queue, update dialog, drop cursor pill and display/relay rows use spacing outside the 4/8/12/16/24 scale. Computed styles in headless Chrome confirm all but the `961` and `1026-1027` rows. `.ccBtn` also contradicts plan slice 4 item 3 (12 px sides). The first run missed this. Key bar 6 px gaps are excluded: plan slice 4 item 6 sets them. |
| N2 | Low, requirement 23 | connection card project link (`web/index.html`, `#connection a`) | On a 320 px touch screen the link is 221x17 px, below the 44 px target. The screenshot audit does not measure links. |
| N3 | Low | `web/session-controls.js:392-396` | Text is left in the unlock field while the status changes (for example the desktop is unlocked locally), then focus leaves: the card is not repainted and the poll does not notify again, so the stale "Session locked" box stays until the next status change. |
| N4 | Low | `web/i18n/*.json` (`ai.copied`, `panel.relayFixAction`) | Packs load for the first time, so older wording now shows: French says "Copié · Coller dans l'IA" where English says "Copied". Placeholders match in all packs. |
| N5 | Low, cosmetic | session mode control, `ja` at 320 px | "現在の画面" wraps leaving one character on the second line. |
| N6 | Low | `ViewerActivity.kt:155-166` | If the page takes over 500 ms to answer Back, the editor closes and the same press also counts as the first "leave" press; a second press within 2 s exits. |

## Packaging of language packs

- **`.deb` (full and headless):** contain all eight `web/i18n/*.json` and the udev rule.
- **OTA bundle:** built in the scratchpad with the release workflow's steps (unstripped binary);
  contains all eight packs. `tar -xzf` in the updater keeps subfolders.
- **Linux serving:** `tailhttp_serve_static` resolves subpaths under the web directory.
- **Windows (read only, not built):** subfolders are included (`windows/CMakeLists.txt:192-195`
  `copy_directory`, `windows/release.ps1:77` `Copy-Item -Recurse`), the installer creates parent
  folders, and `windows/host/TailHTTP.cpp:400` serves subpaths (`.json` as
  `application/octet-stream`). Effect on the 500 KB setup size guideline was not measured.

## Spec requirements not fully met

- 13 (minor): `Direct` is not translated (D3 remainder).
- 19: unproven with Steam or games.
- 22: spacing scale not applied everywhere (N1).
- 23 (minor): project link below 44 px (N2). Accepted, not counted: key bar arrows 38-39 px at
  320 px, and controls the user shrinks below 44 px in the layout editor.

Requirements 1-12, 14-18, 20 and 21 are met in code, automated tests and screenshots.

## Context Sync

- [x] Module `CONTEXT.md` files updated (slices 10 and 12)
- [x] `AGENTS.md` routing: no module or route change
- [x] `icm/_rules/11-stack-adapters.md` updated
- [x] `icm/docs/features.md` and `history.md` updated
- [ ] Run archived and indexed (not done: this stage failed)

## Post-run repo status and audit

- **Repo status:** `main`, ahead of `origin/main` by 15, no source changes; only this stage's
  `04-verify/output/` files are modified. Rebuilt `dist/` and `linux/build-*` are ignored. No package,
  log or `.env` file is tracked. The running GhostDesk service was not touched.
- **Performance:** no issues found. The D9 repaint and storage churn is gone; the eight packs add
  about 90 KB to packages and one pack is fetched per non-English viewer, then cached.
- **Code architecture:** `web/i18n.js` holds a size-cap exception; menu keyboard handling is
  duplicated between `dock-menu.js` and `gamepad.js`; spacing literals are not tokenised and, unlike
  text sizes, no test guards them (N1); D8 remainder.
- **Security:** no issue requiring a change. `/i18n/` is a fixed same-origin path served by the
  existing traversal-checked static handler; packs are applied as text. Controller messages stay
  session-only and bounded; the unlock password is cleared before the request and not kept; the udev
  rule uses `uaccess`, never world-writable.
- **Limitation:** the 1 s missing-update release covers controllers only. A Generic key held when the
  network drops silently is released when the host detects the disconnect.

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
- Any distribution other than KDE neon, and a headless host without a login seat.
- An installed `.deb` or an applied OTA update.
- The Windows package, build and host.
- Real `/dev/uinput` in this review (slice 5 records a manual check).

## Verdict

fail: spec requirement 22 is not met (N1). The fix is a small CSS change. Recorded in `check.md`.
