# Changes — Devices without a shared network (2.1.0)

## Slice N1 — Version bump (2.1.0) & StreamSocket TLS

- Files: `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts` (`2.1.0`, `versionCode = 15`), `android/.../nearby/StreamSocket.kt` (new, 103 lines), `NearbyIdentity.kt` (`nearbySecureStream`, skip linger drain on `StreamSocket`), `sharedTest/.../StreamSocketTest.kt` (new, 4/4 passed), `.blocks/ble-echo.py` (new, 134 lines), `.blocks/INDEX.md`.
- Note: `SSLSocketFactory.createSocket(streamSocket, "127.0.0.1", 0, false)` works cleanly on OpenJDK 17 (TLS 1.3 mutual auth + 1 MiB both ways); Pixel 5 hardware L2CAP throughput test deferred to final checklist.
