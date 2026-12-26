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
