# Master Plan — GhostDesk v2.5.0

Status: done 2026-12-26
Run: `2026-12-26-mesh-discovery-background-walkie-trackpad`

## Goal

Ship GhostDesk v2.5.0 with mesh LAN/Tailscale multi-IP peer discovery, always-online Android background receiving, BLE default ON + "Scan nearby" button, Walkie-Talkie notification Reply button, and Trackpad (virtual mouse hidden) as the web viewer default.

## Slices

- [x] **Slice 1:** Version bump (`2.5.0`, Android `versionCode = 19`) + Trackpad default (`web/control-center.js`, `web/app.js`, `web/mobile-ui.js`, `tests/control-center.test.mjs`).
- [x] **Slice 2:** Linux mesh peer discovery & multi-IP sharing (`linux/src/nearby/tr_nearby_wire.{h,c}`, new `tr_nearby_mesh.{h,c}`, `tr_nearby.h`, `tr_nearby_receive.c`, `tr_nearby_tailnet.c`, `tr_nearby_devices.c`, `linux/CMakeLists.txt`, `linux/tests/test_nearby_wire.c`, new `linux/tests/test_nearby_mesh.c`).
- [x] **Slice 3:** Android mesh peer discovery, persistent Tailscale peer IPs & Android ≤ 13 mDNS fix (`NearbyWire.kt`, new `NearbyMesh.kt`, `NearbyTailnet.kt`, `NearbyAsk.kt`, `NearbyLook.kt`, `NearbyReceive.kt`, `NearbyTracker.kt`, `NearbyDiscovery.kt`, `NearbyHub.kt`).
- [x] **Slice 4:** Always-online background service + BLE default ON + "Scan nearby" button (`Models.kt`, `SettingsRepository.kt`, `NearbyNeeds.kt`, `NearbyService.kt`, `NearbyHub.kt`, `HubScreen.kt`, `AppNav.kt`).
- [x] **Slice 5:** Walkie-Talkie notification "Reply" button (`AndroidManifest.xml`, `WalkieLine.kt`, `WalkieService.kt`, `NearbyHub.kt`, `NearbyNotifications.kt`, `NearbyService.kt`, Android unit tests).
- [x] **Slice 6:** Context Sync, docs, `site/`, full verification gates, `04-verify`, and archive run.
- [ ] **Slice 7:** Commit, push to `main`, watch CI/Release/Pages until `v2.5.0` is public, sync `sabil` and `Pixel 5`.
