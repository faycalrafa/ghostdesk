# Notes of slices 12 and 13 (to be merged into `changes.md` and `check.md`)

## Slice 12 — Contract C10 and Linux picture

- Files: `icm/docs/nearby-services.md`, `linux/src/util/gd_png.{h,c}`, `linux/src/host/tr_host_still.{h,c}`,
  `linux/tests/test_png.c`, `linux/tests/test_host_still.c`, `linux/CMakeLists.txt`, `linux/packaging/deb/build-deb.sh`.
- Deviations:
  - `test_host_still` is added (capture, portal, lock and screen power faked): the plan had no test for the refusals.
  - Screen off is read from `/sys/class/drm/*/dpms` first. `gd_power_get_screen_state` only knows what GhostDesk did
    itself, and starting a capture wakes a sleeping screen.
  - On a portal desktop the session is opened as for a viewer (`tr_portal_phys_acquire(true)`) before the capture, because
    it is kept and shared: opened without a cursor, a later viewer could be without one. It stays open afterwards, as
    after a viewer.
  - A lock that starts while the picture is taken refuses it too.
- Limits: a saved permission that the desktop no longer accepts makes `src/capture/` ask again by itself (its present
  retry), so a window can appear on that computer then. `gd_session_is_locked` only knows
  desktops with `org.freedesktop.ScreenSaver`; elsewhere the picture shows the lock screen.
- Verify: both builds exit 0; `test_png`, `test_host_still` pass; `check_caps.py`, `links.py` exit 0. No picture of a real
  screen was taken.
