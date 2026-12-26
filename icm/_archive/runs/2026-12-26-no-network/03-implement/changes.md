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

## Slice N5 — Services over Bluetooth

- Linux: services cap 12, `fast_only` services (`av`, `cast`), `via_bluetooth` on asks and channels, `tr_nearby_channel_bt.h` (queue code, 64 KiB cap, per-`(device, service)` and 4-device limits), 4 KiB chunks and 1 MiB cap on send and receive, `tr_nearby_set_fast_hook`, folder `list`-only, Opus-only walkie, `slow` reason.
- Android: `SERVICES_MAX` 12, `requiresFast`, `overBluetooth`, 64 KiB queue, 4 KiB chunks and 1 MiB cap on send and receive, `ensureFast` hook, folder `list`-only, Opus-only walkie, `av` fast-only.
- Tests added: `linux/tests/test_bt_services.c` with `test_bt_services_util.h`, `android/.../BtServicesTest.kt` (compiled, not run).
- Deviations: tests not run (deferred by the owner to the end of the programme, after 2.2.0); `NearbyReceive.kt` and `tr_nearby_receive.c` edited so a receiver refuses files > 1 MiB over Bluetooth (B3, not named in the slice); test fixture split into a header for the 500-line cap; nothing sets the fast hooks yet (N6/N7 wire them to `link`); folder operations other than `list` are refused with `slow` by the receiver and do not yet trigger the fast hook on the caller (to wire with `link` in N6/N7); Android has no `cast` service to mark.

## Slice N6 — Wi-Fi path on Linux

- Created: `linux/src/util/gd_hotspot.{h,c}`, `linux/src/services/gd_link.{h,c}`, `gd_link_peer.c`, `gd_link_internal.h`, `linux/src/nearby/tr_nearby_direct.{h,c}`, `linux/tests/test_hotspot.c`, `test_link.c`.
- Edited: `gd_services.{h,c}`, `gd_share_page.c` (folder operations other than list open a direct network first), `tr_nearby_access.c` (screen request over Bluetooth opens one too), `tr_nearby_send.c` (`via_direct`), `tr_nearby_channel.c` (service accessor), `tr_host_nearby.c` (screen probe), `linux/CMakeLists.txt`.
- For N8: state `services.link` = `{state: off|asking|starting|up|ending, device, name, hosting, why: busy|denied|radio|timeout|ended}`; action `link`/`cancel`; the B5 question is a prompt with `service: "link"`.
- Tests added: `test_hotspot`, `test_link` (compiled, not run).
- Deviations: tests deferred to the end of the programme; whoever hosts always sends `{"t":"net"}` once the network is up (the joiner waits for it; a computer's answer also carries `ssid`, `pass`, `port`); the asker adds `"inuse"`; the joiner's `{"t":"up"}` carries `ip` and `port`, the host answers `{"t":"up"}`; B5 asks only when the computer is the asked one (starting the action counts as consent on the asking side); no hook in `tr_nearby_guard` (the hotspot's Wi-Fi interface already counts as a local network); any screen session keeps the network up (sessions do not name their device); only `folder`, `av`, `cast` channels, transfers and access requests count as use; extra files for the 500-line cap; `test_link` covers the asked side only.

## Slice N7 — Wi-Fi path on Android

- Created: `android/.../nearby/LinkNetwork.kt` (`LinkRadio`, `DirectNetwork`, `WifiNetworkSpecifier` / `LocalOnlyHotspot`), `LinkService.kt`, `LinkHub.kt`, `test/.../LinkTest.kt`.
- Edited: `NearbyHub.kt`, `NearbyServices.kt`, `NearbyTransfer.kt`, `NearbyIdentity.kt` (socket of the joined network), `folders/FolderHost.kt`, `FolderVisit.kt` (other than list opens a direct network first), `ui/viewer/ViewerActivity.kt` (bind on a direct address), `data/FileTransferService.kt`, `data/HostApiClient.kt`, `AndroidManifest.xml` (`CHANGE_WIFI_STATE`, `CHANGE_NETWORK_STATE`, `NEARBY_WIFI_DEVICES`, location up to API 32).
- For N8: `NearbyHub.link.status` (`OFF|ASKING|STARTING|UP`, device, name, hosting, why) and `link.cancel()`. Hosting needs the runtime permission `NEARBY_WIFI_DEVICES` (API 33+) or `ACCESS_FINE_LOCATION` with location on (26-32), which nothing asks for yet; without it the phone only joins.
- Tests added: `LinkTest` (compiled, not run).
- Deviations: tests deferred to the end of the programme; `NearbyService.kt` not changed (the open `link` channel already holds the service); `LinkHub.kt` added for the cap; extra files edited (`NearbyServices`, `NearbyTransfer`, `NearbyIdentity`, folders, `HostApiClient`); the hotspot's subnet is added to the guard.

## Slice N8 — Screens and words

- Android: `bluetoothWithoutNetwork` setting (off until agreed) gating BLE advertise/scan; "Find devices without Wi-Fi" under an empty list and a Settings switch, both asking the Bluetooth, `NEARBY_WIFI_DEVICES` (33+) or location (up to 32) permissions and then to turn Bluetooth on (`ui/nearby/BluetoothFind.kt`); "Bluetooth"/"Direct Wi-Fi" card badges; direct-connection banner with Cancel and the B4 sentences over every screen but the viewer (`ui/nearby/LinkBanner.kt`).
- Web Hub: route badges, Bluetooth switch, status and "Turn on Bluetooth", direct-connection banner, B5 prompt text (`hub/link.js`, `hub/link-model.js`); 12 i18n keys.
- Linux: state `ble` {state, on} and device `route`; actions `link/bluetooth-on` and `link/bluetooth` {on}; switch stored as `nearby-bluetooth-off`; `/api/nearby` `via` also says `bluetooth`/`direct`; panel rows name the route; B5 notification text.
- Tests updated: `HubDevicesTest`, `BleHintTest`, `tests/hub.test.mjs`.
- Deviations: CTest and Android unit tests not run (deferred by the owner); on a computer the Bluetooth switch is on until switched off (Android: off until agreed), so N3 behaviour is kept; no change to the folder actions, since `tailhttp` serves each request on its own thread and only that action waits (state and Cancel keep working); extra files edited (`tr_nearby_trust.{h,c}`, `tr_ble_bridge.c`, `tr_nearby_notify_access.c`, `tr_host_nearby.c`, `tr_panel_nearby.c`, `tr_panel_state.h`, `AppNav.kt`, `NearbyNeeds.kt`, `NearbyHub.kt`, `NearbySection.kt`, `BleHintTest.kt`); the CLI and share-dialog "no devices" sentences were not reworded.

## Slice N9 — Catalog, site, docs, contexts, history

- Files: `icm/docs/{nearby-services,features,history,roadmap-todos,no-network-plan,cast-and-tv-plan}.md`, `icm/docs/site-coverage.json`, `site/{index,features}.html`, `linux/`, `android/`, `web/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`.
- The CLI and Android share-dialog "no devices" sentences now name Bluetooth (`cli_nearby.c`, `ShareTargetDialog.kt`; neither surface has translations).
- B1 to B6 were written as implemented (N6 to N8 deviations included), not copied from the spec.
- Deviations: `features.html` and two code strings edited beyond the slice's list; full verification deferred.
