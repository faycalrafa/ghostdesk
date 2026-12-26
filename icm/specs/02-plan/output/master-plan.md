# Master plan — Devices without a shared network (2.1.0)

- Run slug: `no-network` (archive folder: `icm/_archive/runs/2026-12-26-no-network/`)
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: approved 2026-12-26 by Faycal Rafa (deferred real-device Pixel 5 testing and release tagging until all releases' code is finished)

## Slice checklist

Executed strictly in order, one fresh `slice-worker` subagent per slice, local commit after each passing slice.

- [x] Slice N1 — Version bump (`2.1.0`) & Proof: TLS over a stream socket
- [x] Slice N2 — Routes that are not an address (Linux + Android)
- [x] Slice N3 — Bluetooth on Linux
- [x] Slice N4 — Bluetooth on Android
- [ ] Slice N5 — Services over Bluetooth (`ANY` vs `FAST`, 64 KiB queue, 4 KiB chunks, Opus-only walkie)
- [ ] Slice N6 — Wi-Fi path (`link` + `nmcli` hotspot) on Linux
- [ ] Slice N7 — Wi-Fi path (`link` + Android `WifiNetworkSpecifier` / `LocalOnlyHotspot`) on Android
- [ ] Slice N8 — Screens and words (Android, Web Hub, Linux Panel, i18n)
- [ ] Slice N9 — Catalog, site, docs, contexts, and history for `2.1.0`

## Contracts (B1–B6)

See `icm/specs/01-spec/output/spec.md` (mirrored to `icm/docs/nearby-services.md` in Slice N9).

## Slice details

### Slice N1 — Version bump (`2.1.0`) & Proof: TLS over a stream socket
- Bump `VERSION` → `2.1.0`, `linux/CMakeLists.txt` → `2.1.0`, `android/app/build.gradle.kts` → `versionName = "2.1.0"`, `versionCode = 15`.
- Create `android/.../nearby/StreamSocket.kt` wrapping `(InputStream, OutputStream, onClose)` as a `Socket`.
- Update `android/.../nearby/NearbyIdentity.kt` with `nearbySecureStream(...)` (using `SSLSocketFactory` or an `SSLEngine` fallback if `SSLSocketFactory` rejects `StreamSocket`) proving mutual TLS over `StreamSocket`.
- Create `android/app/src/sharedTest/java/com/ghostdesk/android/StreamSocketTest.kt` verifying mutual `peerId`, 1 MiB transfer integrity, and watchdog/abort close over pipes.
- Create `.blocks/ble-echo.py` (stdlib only, header + JSON output + `--psm`/`--target-port`) and index it in `.blocks/INDEX.md`.
- Verify: `StreamSocketTest`, `:app:compileDebugAndroidTestKotlin`, `:app:assembleDebug`, `tests/version.test.mjs`, `py_compile .blocks/ble-echo.py`, `links.py`, `check_caps.py`.

### Slice N2 — Routes that are not an address
- Linux: `tr_nearby_route.h` (4 route kinds in B6 order + `tr_nearby_bt_addr_t`), update `tr_nearby.h` (shrink below 490 lines), `tr_nearby_guard.{h,c}` (`tr_nearby_bt_key` in `0xF0000000..0xFFFFFFFF`, `tr_nearby_key_is_bluetooth`, global 10-strike BT stranger block), `tr_nearby_tls.{h,c}` (`tr_nearby_dial`), `tr_nearby_devices.c`, `tr_nearby_access.c` (refuse screen access with `"unavailable"` over BT), create `linux/tests/test_nearby_routes.c`.
- Android: `NearbyDiscovery.kt` (`NearbyRouteKind`, optional BT fields on `NearbyRoute`, keep `tailnet` compat getter), `NearbyTailnet.kt` (`mergeDevices` sorts B6), `NearbyGuard.kt` (BT keys + global 10-strike BT limit), `NearbyAccess.kt` (refuse access over BT), add/update `NearbyTailnetTest.kt`/`NearbyRoutesTest.kt`.
- Verify: Linux full + headless builds, `test_nearby_routes|test_nearby|test_nearby_access|test_nearby_tailnet`, Android `Nearby*` tests + `assembleDebug`, `check_caps.py`.

### Slice N3 — Bluetooth on Linux
- Create `tests/fixtures/ble-hints.json` (shared B1 vectors for C and Kotlin).
- Create `linux/src/nearby/tr_ble.h`, `tr_ble_hint.c`, `tr_ble_l2cap.c` (kernel constants, PSM 0 listen, non-blocking accept/connect), `tr_ble_bluez.c` (`sd-bus` under `HAVE_SYSTEMD`, injectable bus/backend for tests, never auto-powers-on an off adapter).
- Wire into `tr_nearby.c`, `tr_nearby_receive.c`, `tr_nearby_devices.c`, `tr_nearby_tls.c`, `linux/CMakeLists.txt` (both full and headless, GUI-free).
- Create `linux/tests/test_ble.c` testing B1 fixture vectors, hour-window matching, encode/decode, and BlueZ state machine.
- Verify: Linux full + headless builds, `test_ble|test_nearby_routes|test_nearby|test_nearby_channel`, `check_caps.py`.

### Slice N4 — Bluetooth on Android
- Create `android/.../nearby/BleHint.kt`, `BleLink.kt` (API 29+ L2CAP CoC over `StreamSocket`), `BleFinder.kt` (advertise LOW_POWER/BALANCED, scan only when open or 20 s pending, pause scan while BT HID connected), `NearbyBle.kt` (keeps `NearbyHub.kt` ≤ 500 lines).
- Update `NearbyHub.kt`, `NearbyNeeds.kt`, `NearbyListener.kt`, `AndroidManifest.xml` (`BLUETOOTH_SCAN` `neverForLocation`, `BLUETOOTH_CONNECT`, `BLUETOOTH_ADVERTISE`).
- Create `android/app/src/test/java/com/ghostdesk/android/BleHintTest.kt` loading `tests/fixtures/ble-hints.json`.
- Verify: Android `Ble*` + `Nearby*` tests, `lintDebug`, `assembleDebug`, `check_caps.py`.

### Slice N5 — Services over Bluetooth
- Linux: bump `TR_NEARBY_SERVICES_MAX` & `GD_SERVICES_MAX` to 12; add `ANY`/`FAST` speed & `via_bluetooth` flags; enforce 64 KiB BT queue cap, 1 BT channel per `(device, service)`, max 4 BT devices, 4 KiB file chunks & ≤ 1 MiB total over BT with pluggable `upgrade_fast` hook; Opus-only walkie over BT; folder `list`-only over BT; `av`/`cast` `FAST`. Keep `tr_nearby_channel.c` ≤ 500 lines. Add `test_bt_services.c` (B3 matrix + 60 kB/s throttled stream chat ≤ 500 ms).
- Android: bump `SERVICES_MAX` to 12; `requiresFast`, `overBluetooth`, 64 KiB queue, 4 KiB chunks & ≤ 1 MiB cap, pluggable `ensureFast` hook; Opus-only walkie, folder `list`-only, `av` `FAST`. Add/update `BtServicesTest.kt`.
- Verify: Linux full + headless + targeted CTests, Android unit tests + `lintDebug` + `assembleDebug`, `check_caps.py`.

### Slice N6 — Wi-Fi path on Linux
- Create `linux/src/util/gd_hotspot.{h,c}` (`GHOSTDESK_NMCLI`, `GhostDesk-Direct` 5→2.4 GHz, `GhostDesk-Join` hidden 2 tries, password via 0600 temp `passwd-file` never argv/log, `link-restore.json` recovery).
- Create `linux/src/services/gd_link.{h,c}` (B4 `link` service, B5 prompt, 30 s timeout, 60 s idle teardown, `TR_NEARBY_DIRECT` route injection, subnet guard hook).
- Wire into `gd_services.c`, `tr_nearby_guard.{h,c}`, `linux/CMakeLists.txt`.
- Create `linux/tests/test_hotspot.c` (fake `nmcli` script) and `linux/tests/test_link.c`.
- Verify: Linux full + headless + `test_hotspot|test_link|test_host_hub|test_nearby_routes`, `check_caps.py`.

### Slice N7 — Wi-Fi path on Android
- Create `android/.../nearby/LinkNetwork.kt` (`WifiNetworkSpecifier`, `socketFactory`, `bindProcess`, `LocalOnlyHotspot` API-gated) and `LinkService.kt` (B4, 30 s timeout, 60 s idle teardown, `ensureFast` hook, `LinkStatus`). Add `LinkHub.kt` if needed to keep `NearbyHub.kt` ≤ 500 lines.
- Wire into `NearbyHub.kt`, `NearbyService.kt`, `ViewerActivity.kt` (bind/unbind on `DIRECT`), `FileTransferService.kt`, `AndroidManifest.xml`.
- Create `android/app/src/test/java/com/ghostdesk/android/LinkTest.kt`.
- Verify: Android `LinkTest` + `Nearby*`, `lintDebug`, `minifyReleaseWithR8`, `assembleDebug`, `check_caps.py`.

### Slice N8 — Screens and words
- Android: `bluetoothWithoutNetwork` setting, route badges on `DeviceCard`, empty-hub `"Find devices without Wi-Fi"` + BT status, direct-link progress banner + cancel + B4 error sentences, `SettingsSheet` switch.
- Web Hub & i18n: route badges, empty-state BT status + `"Turn on Bluetooth"`, direct-link banner, B5 prompt text, BT switch; add strings via `.blocks/i18n-add.py`.
- Linux: `gd_services.c` (`route` field + `ble` state + `bluetooth-on` action), `tr_panel_rows_view.c` badges.
- Update `HubDevicesTest.kt`, `tests/hub.test.mjs`, `tests/i18n.test.mjs`.
- Verify: Node hub/i18n/tokens tests, `minify-web.py --check`, Linux builds + targeted CTests, Android `HubDevicesTest` + `lintDebug` + `assembleDebug`, `links.py`, `check_caps.py`.

### Slice N9 — Catalog, site, docs, contexts, and history
- Append B1–B6 to `icm/docs/nearby-services.md`.
- Update `icm/docs/features.md`, `icm/docs/site-coverage.json`, `site/index.html` (`#next`, keep `data-after="1.10.0"`), `site/features.html`, `icm/docs/history.md`, `icm/docs/roadmap-todos.md`, `icm/docs/no-network-plan.md`, `linux/CONTEXT.md`, `android/CONTEXT.md`, `web/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`.
- Verify: `tests/site.test.mjs`, `tests/version.test.mjs`, `tests/i18n.test.mjs`, `links.py`, `check_caps.py`, `check_icm.py`.

## Full verification & archive (after Slice N9)
Run all active suites once, write `04-verify/{verify,check}.md`, archive to `icm/_archive/runs/2026-12-26-no-network/`, update `icm/_archive/runs/INDEX.md`, verify `check_icm.py --require-clean-specs`, commit, push to `main`, watch CI green, then hand back to the planning model for `2.2.0` (`cast-and-tv-plan.md`).
