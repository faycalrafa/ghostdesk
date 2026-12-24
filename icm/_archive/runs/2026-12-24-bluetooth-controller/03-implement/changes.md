## Slice 1 — read the controller on Android

- Files changed: `ControllerState.kt` (new), `ViewerController.kt` (new), `ViewerActivity.kt` (all under `android/app/src/main/java/com/ghostdesk/android/ui/viewer/`)
- Tests added: `android/app/src/test/java/com/ghostdesk/android/ControllerStateTest.kt` (8)
- Deviations: none

## Slice 2 — use it in the viewer

- Files changed: `web/gamepad-physical.js` (new), `web/gamepad-model.js`, `web/gamepad.js`, `web/index.html`, `web/gamepad.css`, `web/i18n.js`, `web/i18n/*.json` (8), `.blocks/web-shots.py`
- Tests added: `tests/gamepad-physical.test.mjs` (5)
- Deviations: none

## Slice 3 — docs, site and version

- Files changed: `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts`, `web/CONTEXT.md`, `android/CONTEXT.md`, `tests/CONTEXT.md`, `icm/docs/features.md`, `icm/docs/history.md`, `site/index.html`
- Tests added: none
- Deviations: none

## Small fix after the first verification

- Files changed: `web/gamepad.js`, `ControllerState.kt`, `ViewerController.kt`, `ViewerActivity.kt`,
  `ControllerStateTest.kt`, `tests/web_smoke.py`, `tests/CONTEXT.md`
- Tests added: `tests/e2e/smoke/gamepad_checks.py`, `quickTriggerTapIsKept`
