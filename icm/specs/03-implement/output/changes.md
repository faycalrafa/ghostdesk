# Changes — reach-and-calls

## Slice 1 — Version, contracts document, shared library

Files changed: `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts`,
`icm/docs/{reach.md,nearby-services.md,CONTEXT.md}`, `shared/{CMakeLists.txt,CONTEXT.md}`,
`shared/reach/{lo_reach.h,lo_seal.c,lo_trace.c,lo_find.c}`, `shared/third_party/` (Monocypher, KCP,
libsecp256k1, README.md), `android/app/src/main/cpp/{CMakeLists.txt,lo_jni.c}`,
`android/app/src/main/java/com/ghostdesk/android/reach/ReachNative.kt`, `.github/workflows/{ci,release}.yml`,
`icm/_rules/11-stack-adapters.md`, `.blocks/{reach-vectors.py,INDEX.md}`, `.gitignore`.

Tests added: `linux/tests/test_reach_find.c`, `tests/fixtures/reach-find.json`.

Deviations:
- libsecp256k1's own `CMakeLists.txt` needs its `cmake/` folder, which the plan does not copy. The file is kept
  unchanged but not run: `shared/CMakeLists.txt` compiles the three source files, with small tables
  (`ECMULT_WINDOW_SIZE=6`, 22 KiB signing table). Test-vector files are left out with the tests.
- `externalNativeBuild.cmake.version = "3.31.6"` is set as well, else Gradle asks for another CMake.
- `.gitignore` gets `android/app/.cxx/`.
- `lo_seal` and `lo_open` refuse empty plain text, so 0 always means failure.
- `ReachNative.wipe` fills the Kotlin array; it needs no native call.

## Slice 2 — Linux: search on every interface

Files changed: `linux/src/nearby/tr_nearby_{discovery,beacon,scan}.c`, `tr_nearby_{beacon,scan}.h` (new),
`tr_nearby_devices.c`, `tr_nearby_mesh.{c,h}`, `tr_nearby.{c,h}`, `linux/src/cli_nearby.c`,
`linux/src/host/tr_host_nearby.c`, `linux/CMakeLists.txt`, `linux/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`,
`linux/tests/test_host_nearby.c`.

Tests added: `linux/tests/test_nearby_beacon.c`.

Deviations:
- `tests/test_host_nearby.c` fakes the engine, so it got two empty fakes for the new calls.
- The mesh also accepts loopback hints and answers while loopback is the only network, and no longer stops
  when there is no own network; without this neither the beacon nor the search could list anything there.
- Test hook `tr_nearby_test_discovery()` keeps the new test on 127.0.0.1 and picks the port of the search.
  "An entry of another net is dropped" is tested on the pure filter `tr_nearby_discovery_wants()`.
- `tr_nearby_scan_now` and `tr_nearby_search_json` (builds `search`, so the host file stays under 500 lines)
  are declared in `tr_nearby_scan.h`.
- `beacon` and `mdns` count addresses heard since the network came up; `search` those of the last search.
- `ghostdesk nearby scan` waits the full 6 s.

## Slice 3 — Android: search on every interface

Files: `android/app/src/main/java/com/ghostdesk/android/nearby/{NearbyBeacon,NearbyScan,NearbySubnets}.kt` (new), `nearby/{NearbyDiscovery,NearbyMesh,NearbyHub}.kt`, `android/CONTEXT.md`.

Tests added: `android/app/src/test/java/com/ghostdesk/android/NearbyBeaconTest.kt` (4).

Deviations:
- `NearbyHub.kt` (not listed): one line, passing `mesh::onNetworkChanged` to `NearbyDiscovery`.
- `NearbyScan.run` takes the own `Inet4Address` instead of a `NearbySubnet`, whose address is private in `NearbyGuard.kt` (not to be touched).
- The beacon also compares its interfaces every 20 s, because the network callback does not report an own hotspot.
- `nearbyInterfaces()` leaves out interfaces that carry only mobile data, which covers the cellular rule for beacon and scan.
