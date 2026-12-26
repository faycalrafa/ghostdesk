# Changes — Devices without a shared network (2.1.0)

## Slice N1 — Version bump (2.1.0) & StreamSocket TLS

- Files: `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts` (`2.1.0`, `versionCode = 15`), `android/.../nearby/StreamSocket.kt` (new, 103 lines), `NearbyIdentity.kt` (`nearbySecureStream`, skip linger drain on `StreamSocket`), `sharedTest/.../StreamSocketTest.kt` (new, 4/4 passed), `.blocks/ble-echo.py` (new, 134 lines), `.blocks/INDEX.md`.
- Note: `SSLSocketFactory.createSocket(streamSocket, "127.0.0.1", 0, false)` works cleanly on OpenJDK 17 (TLS 1.3 mutual auth + 1 MiB both ways); Pixel 5 hardware L2CAP throughput test deferred to final checklist.

## Slice N2 — Routes that are not an address (Linux + Android)

- Linux: created `tr_nearby_route.h` (4 route kinds B6 order), `tests/test_nearby_nonip_routes.c` (registered as `test_nearby_routes`); updated `tr_nearby.h` (484 lines), `tr_nearby_guard.{h,c}` (`htonl`/`ntohl` BT keys in `240.0.0.0/4`, global 10-strike/10-min BT bucket), `tr_nearby_tls.{h,c}` (`tr_nearby_dial` + weak `tr_ble_connect`), `tr_nearby_devices.c`, `tr_nearby_send.c`, `tr_nearby_access.c` (`"unavailable"` over BT), `tr_nearby.c`, `tr_nearby_receive.c`, `CMakeLists.txt`.
- Android: updated `NearbyDiscovery.kt` (`NearbyRouteKind`, `NearbyRoute.bluetooth`), `NearbyTailnet.kt` (4-kind B6 merge), `NearbyGuard.kt` (sealed `PeerKey` + global 10-strike BT bucket), `NearbyServices.kt`, `NearbyAccess.kt`, `NearbyTransfer.kt`, `NearbyReceive.kt`, `NearbyTailnetTest.kt`; created `NearbyRoutesTest.kt` (4/4).
- Fixed endianness catch: `tr_nearby_bt_key()` stores `htonl(0xF0000000u | (fnv1a32 & 0x0FFFFFFFu))` so little-endian LAN IPs ending in `240..255` are never misclassified as Bluetooth.

## Slice N3 — Bluetooth on Linux

- Created: `tests/fixtures/ble-hints.json` (shared B1 vectors for C and Kotlin), `linux/src/nearby/tr_ble.h` (115 lines), `tr_ble_hint.c` (111 lines, RFC 5869 HKDF-SHA-256 + HMAC-SHA-256), `tr_ble_l2cap.c` (150 lines, kernel constants + `_Static_assert` on 14-byte `sockaddr_l2` + strong `tr_ble_connect`), `tr_ble_state.c` (96 lines), `tr_ble_bluez.c` (486 lines, `GHOSTDESK_HAS_SDBUS` BlueZ backend), `tr_ble_bridge.c` (333 lines), `linux/tests/test_ble.c` (312 lines).
- Edited: `tr_nearby.h` (497 lines), `tr_nearby.c`, `tr_nearby_devices.c` (493 lines), `tr_nearby_receive.c` (467 lines), `tr_nearby_tailnet.c`, `tr_nearby_auto.c`, `tr_nearby_tls.c`, `test_nearby_nonip_routes.c` (`-Wl,--wrap=tr_ble_connect`), `linux/CMakeLists.txt`.
- Reused existing CMake macro `GHOSTDESK_HAS_SDBUS`; BlueZ backend never auto-powers an off adapter.

## Slice N4 — Bluetooth on Android

- Created: `android/.../nearby/BleHint.kt` (138 lines), `BleLink.kt` (217 lines, API 29+ L2CAP CoC over `StreamSocket`), `BleFinder.kt` (251 lines, 31-byte legacy ad + scan response, pause scan on HID), `NearbyBle.kt` (242 lines), `test/.../BleHintTest.kt` (180 lines, 12/12 shared `ble-hints.json` vectors).
- Edited: `NearbyNeeds.kt`, `NearbyListener.kt`, `NearbyTransfer.kt`, `NearbyHub.kt` (492 lines, down from 498), `AndroidManifest.xml` (`BLUETOOTH_SCAN` `neverForLocation`, `ACCESS_FINE_LOCATION` `maxSdkVersion="30"`).
