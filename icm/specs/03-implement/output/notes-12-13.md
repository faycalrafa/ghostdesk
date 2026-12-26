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

## Slice 13 — Linux service `screen`

- Files: `linux/src/services/gd_screen.{h,c}`, `gd_screen_page.c`, `gd_screen_internal.h`, `gd_services.{h,c}`,
  `linux/src/host/tr_host_nearby.c`, `tr_host_hub.c`, `linux/tests/test_screen.c`, `linux/CMakeLists.txt`; also
  `linux/tests/test_host_hub.c` (the picture route) and `linux/tests/test_host_nearby.c` (a stand-in for `tr_host_still`).
- Decisions:
  - Parts are at most 262 143 bytes (the contract), not 256 KiB (the slice): the kind counts in a packet's limit. The last
    part is at most 16 KiB, because a closing channel has 500 ms for what is still queued.
  - The asker shows `ready` once the channel has ended, not at the last byte, so that data after the end still makes it
    `invalid`. Without a `bye` it ends the channel itself after 15 s and keeps the whole picture.
  - `ended` before all bytes came is `invalid`. A second `image` message, data before it, and an empty part are too.
  - The notice is shown when any part was sent, also when the asker hung up half way. A friend appears under the
    name it was accepted with.
  - `shoot` for a device whose picture is on its way returns the present channel. At most 4 devices at a time.
  - `failed` entries leave the state after 60 s, like pictures.
- Not done, because the slice forbids `nearby/` and the run forbids `web/`:
  - The friend's question reads "<name> wants to connect". `wish()` in `linux/src/nearby/tr_nearby_notify_access.c` needs
    `{"screen", "wants a picture of this screen"}`, or the owner does not know what they allow.
  - `web/hub/` has no `hub.service.screen`, so its prompt shows the bare word `screen`.
- A 2.2 computer answers `unavailable`, not `invalid`, to a service it does not know (`tr_nearby_service_asked`), so
  "Update GhostDesk on <name>" cannot be chosen from the reason there.
- Verify: see below.

## Verification results

- Both builds exit 0. `ctest -R '^test_(screen|av|bt_services|host_hub)$'`: 4 of 4 pass.
- `test_screen` and `test_host_still` 15 times in a row; with `test_png` also under AddressSanitizer, UBSan and ThreadSanitizer: pass.
  Without the trust check at open `test_screen` fails, as it should.
- Full CTest without `test_mdns`, one at a time: 65 of 65 pass. With `-j4`, `test_nearby_channel` and `test_nearby_pairing` failed
  once; both passed alone right after.
- `check_caps.py` and `links.py` exit 0.
- Not verified: a picture of a real screen on any desktop, a real portal, a real notification, two real devices, the built `.deb`.
