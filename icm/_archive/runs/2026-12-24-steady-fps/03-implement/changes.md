## Slice 1 — pace frames in both captures

- Files: `linux/src/capture/tr_frame_pacer.h` (new), `linux/tests/test_frame_pacer.c` (new),
  `linux/CMakeLists.txt`, `linux/include/tr_capture.h`, `linux/src/capture/tr_capture_internal.h`,
  `tr_capture_pipewire_internal.h`, `tr_capture_pipewire.h`, `tr_capture_pipewire.c`, `tr_capture_hypr.c`
- Tests added: `test_frame_pacer`
- Deviations: none

## Slice 2 — host picks steady or variable

- Files: `linux/src/session/tr_game_presets.h`, `.c`, `linux/src/host/tr_host_internal.h`,
  `tr_host_offer.c`, `tr_host_media.c`, `tr_host_sessions.c`, `linux/tests/test_game_presets.c`,
  `test_host_media_wire.c`
- Tests added: `gd_preset_is_steady` and NULL-parse checks in `test_game_presets`
- Deviations: none

## Slice 3 — viewer sends quality live

- Files: `web/panels.js`, `tests/quality.test.mjs`, `linux/CONTEXT.md`, `icm/docs/features.md`,
  `icm/_rules/11-stack-adapters.md`, `icm/docs/history.md`
- Tests added: live quality change sends the preset (`tests/quality.test.mjs`)
- Deviations: none
