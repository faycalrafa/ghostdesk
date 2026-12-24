# Run archive index

One row per finished pipeline run, appended by `specs/04-verify` (`_rules/03-docs-and-context-sync.md`
§3).
Read this file only for bug-fix or regression triage (`_rules/00-invariants.md`, Archive
access); then open only the matching run's `03-implement/changes.md` and `04-verify/verify.md`.

| Date | Run Slug | Summary | Modules / Key Files Touched | Path |
|---|---|---|---|---|
| 2026-12-24 | control-center-gamepad | One Control Center and quality setting, even dock and spacing, Android virtual Xbox, PlayStation and Generic controllers; third verification passed, one minor overlap open | web/ (gamepad*.js, control-center.js, *.css, i18n/), linux/src/input/tr_gamepad.c, linux/src/host/, linux/packaging/, android/ viewer | `icm/_archive/runs/2026-12-24-control-center-gamepad/` |
| 2026-12-24 | steady-fps | Steady 30/60 fps pacing for the 720p presets, maximum-only pacing for Native and Data Saver, live preset changes; verification passed, wlroots path not run live | linux/src/capture/ (tr_frame_pacer.h), linux/src/host/, linux/src/session/, web/panels.js, site/ | `icm/_archive/runs/2026-12-24-steady-fps/` |
| 2026-12-24 | bluetooth-controller | A controller paired with the phone drives the virtual controller; first verification found a layout editor bug, fixed; no real controller tried | android/ viewer (ViewerController.kt, ControllerState.kt), web/gamepad-physical.js, web/gamepad.js, tests/e2e/smoke/gamepad_checks.py | `icm/_archive/runs/2026-12-24-bluetooth-controller/` |
