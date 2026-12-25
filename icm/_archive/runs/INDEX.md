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
| 2026-12-24 | nearby-sharing-wifi | Step 1 of nearby sharing: discovery on one Wi-Fi, encrypted send with accept or refuse, Linux and Android; resolution and refresh rate menus; two security reviews, all serious findings fixed; never tried between a real phone and computer | linux/src/nearby/, linux/src/mdns/tr_mdns_browse.c, linux/src/panel/, linux/src/host/tr_host_nearby.c, android/ nearby/ and ui/, web/quality.js, web/quality-menus.js | `icm/_archive/runs/2026-12-24-nearby-sharing-wifi/` |
| 2026-12-25 | nearby-sharing-tailscale | Step 2 of nearby sharing: discovery and transfers over Tailscale with the local network first, and `Send to GhostDesk` in file managers; security review with all ten findings fixed; tried between a Pixel 5 and a KDE computer | linux/src/nearby/ (tr_nearby_tailnet.c, tr_nearby_menu*.c, tr_nearby_devices.c), linux/src/host/tr_host_nearby.c, linux/src/cli_nearby.c, android/ nearby/ and ui/ | `icm/_archive/runs/2026-12-25-nearby-sharing-tailscale/` |
