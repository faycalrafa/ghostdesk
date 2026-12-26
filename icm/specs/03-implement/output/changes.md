# Changes — 2.3.0 UI/UX transformation

## Slice 1 — Version 2.3.0, picture block, slow-phone tests

- Files: `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts`, `.blocks/{phone-shots.py,android-shots.py,INDEX.md}`,
  `NearbyPairingPeers.kt`, `NearbyOwnerTest.kt`, `NearbyAutoTest.kt`, `NearbyHubDeviceTest.kt`.
- Tests: `threeDevices` and `theLatestDecisionCounts` failed on the phone; both pass on a slow emulator now.
- Deviation: accounts were already kept in a `ConcurrentHashMap`, so that was not why `threeDevices` failed. Its clock jumped
  1 s every 50 ms, also while devices paired, so a 10 s limit ran out in half a second. The clock now jumps only while nobody
  pairs (`NearbyAutoTest.kt`, not listed). `getOrPut` became `computeIfAbsent`, which derives once also for two threads.
- Deviation: `android-shots` got `--steps` (runs `phone-shots` on its own emulator, to try the block without a phone) and
  `--pictures` (which tests run again at font scale 1.5). `phone-shots` also lists steps it could not read in `unread`:
  Android refuses to describe a screen that never rests, such as one with the moving ghost.

## Slice 2 — Shared gamepad page

- Files: `web/pad/{index.html,pad.js,pad.css}`, `web/gamepad-logic.js`, `web/gamepad.js`, `web/index.html`, `web/i18n.js`,
  `web/i18n/*.json`, `tests/pad.test.mjs`, `scripts/minify-web.py`, `.blocks/{hub-shots.py,INDEX.md}`.
- Tests: `tests/pad.test.mjs` (8). Pictures of all presets, the menu, the editor and a real controller at 800x360, 640x320,
  1180x760 and 360x740 with `hub-shots --page /pad/index.html`: no page error, no overflow.
- `mountPad({ layer, bar, bridge, preset })` returns `{ setPhysical, back }`; the phone page puts them on `window` as
  `padPhysical` and `padBack`. `preset` is used until one was chosen on the page. `bridge.preset(name)` is also called once at
  the start, which tells the app that the page is ready. The page mounts itself only with `data-pad` on `<html>`.
- Deviation: only stick movement waits for the 8 ms; a button or trigger goes at once, as in the viewer, or a short tap could vanish.
- Deviation: `pad.js` is 340 lines instead of about 220 (menu with keys, Guide, labels); the cap is 500.
- Deviation: `minify-web.py` leaves `pad/` out of the host's bundle. Bundling removes the modules it imports, and only the apps show it.
