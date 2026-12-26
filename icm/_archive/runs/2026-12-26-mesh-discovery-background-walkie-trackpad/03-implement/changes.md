# Changes — GhostDesk v2.5.0

- **Version bump:** `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts` (`2.5.0`, Android `versionCode = 19`).
- **Web viewer:** `web/control-center.js`, `web/app.js`, `web/mobile-ui.js`, `tests/control-center.test.mjs` — Trackpad (virtual mouse hidden) default when unset; ordered first in Control Center.
- **Linux mesh discovery:** `linux/src/nearby/tr_nearby_wire.{h,c}`, new `tr_nearby_mesh.{h,c}`, `tr_nearby.h`, `tr_nearby_receive.c`, `tr_nearby_tailnet.c`, `tr_nearby_devices.c`, `linux/CMakeLists.txt`, `linux/tests/test_nearby_wire.c`, new `linux/tests/test_nearby_mesh.c`, `linux/tests/test_nearby_tailnet.c`.
- **Android mesh discovery:** `NearbyWire.kt`, new `NearbyMesh.kt` (`NearbyPeerIpStore`, `NearbyLanMesh`, `NearbyMeshCoordinator`), `NearbyAsk.kt`, `NearbyLook.kt`, `NearbyTailnet.kt`, `NearbyReceive.kt`, `NearbyTracker.kt`, `NearbyDiscovery.kt`, `NearbyHub.kt`, new `NearbyMeshTest.kt`.
- **Android always-online + BLE + Scan nearby:** `Models.kt`, `SettingsRepository.kt`, `NearbyNeeds.kt`, `NearbyService.kt`, `HubScreen.kt`, `AppNav.kt`, `NearbyHubTest.kt`, `BleHintTest.kt`.
- **Android Walkie-Talkie notification Reply:** `AndroidManifest.xml`, `WalkieLine.kt`, `WalkieService.kt`, `NearbyHub.kt`, `NearbyNotifications.kt`, `NearbyService.kt`, `WalkieTest.kt`.
- **Docs & site:** `site/index.html`, `icm/docs/features.md`, `icm/docs/nearby-services.md`, `icm/docs/history.md`.
