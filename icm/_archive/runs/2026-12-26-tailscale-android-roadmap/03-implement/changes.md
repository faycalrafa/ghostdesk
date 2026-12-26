## Slice 1 — Version bump and Tailscale grant fallback

- **Files changed:** `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts`, `linux/src/host/tr_host_access.c`, `linux/src/nearby/tr_nearby_access.c`, `linux/tests/test_peers_auth.c`
- **Tests added:** Updated `test_access()` in `linux/tests/test_peers_auth.c` to assert Tailscale grant fallback (direct IP-bound grant when `serve_started == false`, revoke + tick cleanup, Serve HTTPS fast path when `serve_started == true`). Checked `linux/tests/test_nearby_access.c`; no changes needed.
- **Deviations:** None.

## Slice 2 — Android Tailscale fallback and URL copy

- **Files changed:** `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyAccess.kt`, `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubConnect.kt`, `android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt`, `android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceSheet.kt`, `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubViewModel.kt`, `android/app/src/main/java/com/ghostdesk/android/AppNav.kt`, `android/app/src/sharedTest/java/com/ghostdesk/android/NearbyAccessTest.kt`, `android/app/src/test/java/com/ghostdesk/android/HubConnectTest.kt`, `android/app/src/test/java/com/ghostdesk/android/DeviceSheetTest.kt`
- **Tests added:** `tailscaleGrantFallsBackToPortAndTokenWithoutUrl` in `NearbyAccessTest.kt` (via extracted `internal fun applyNearbyGrant` since `reach()` enforces `isOverTailnet` on loopback), `copyUrlFormatGrantAndFallback` in `HubConnectTest.kt`, `copyRemoteDesktopUrlComesFirst` (and updated `whatTakesAwayComesLast`) in `DeviceSheetTest.kt`.
- **Deviations:** Extracted `internal fun applyNearbyGrant` inside `NearbyAccess.kt` so unit tests can exercise `route.tailnet == true` grant mapping directly without requiring a `100.64.0.0/10` network socket.

## Slice 3 — Fix Android discovery and pairing

- **Files changed:** `android/app/src/main/java/com/ghostdesk/android/nearby/BleFinder.kt`, `android/app/src/main/java/com/ghostdesk/android/nearby/BleLink.kt`, `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyBle.kt`, `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyDiscovery.kt`, `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt`, `android/app/src/main/java/com/ghostdesk/android/ui/nearby/BluetoothFind.kt`, `android/app/src/main/java/com/ghostdesk/android/AppNav.kt`, `android/app/src/test/java/com/ghostdesk/android/BleHintTest.kt`, `android/app/src/test/java/com/ghostdesk/android/NearbyDiscoverySubnetsTest.kt` (created)
- **Tests added:** `blePeerDefaultsDeviceToNull` in `BleHintTest.kt`, `acceptsHotspotAndLanSubnets` and `rejectsVpnCellularLoopbackP2pDownAndHostPrefixes` in `NearbyDiscoverySubnetsTest.kt`.
- **Deviations:** None (`NearbyDiscovery.kt` is 497 lines, within the 500-line cap; slightly above the ~465 estimate).

## Slice 4 — Android Bluetooth HID keys

- **Files changed:** `android/app/src/main/java/com/ghostdesk/android/remote/HidKeymap.kt`, `android/app/src/main/java/com/ghostdesk/android/remote/HidReports.kt`, `android/app/src/test/java/com/ghostdesk/android/HidReportsTest.kt`
- **Tests added:** `printScreenModifierDomCodesAndZeroUsageFiltering` in `HidReportsTest.kt` covering `PrintScreen` (`0x46`), all 8 modifier DOM codes mapping to `usage == 0` with their matching modifier bits (including combined held modifier `AltRight` + `SHIFT`), and zero-usage filtering in `HidReports.keyboard()`.
- **Deviations:** None.

## Slice 5 — Desktop URL copy and Tailscale peers

- **Files changed:** `desktop/src/shared/state.ts`, `desktop/src/shared/api.ts`, `desktop/src/main/calls.ts`, `desktop/src/main/state.ts`, `desktop/src/main/main.ts`, `desktop/src/ui/devices/deviceModel.ts`, `desktop/src/ui/devices/DeviceList.tsx`, `desktop/src/ui/devices/DevicePage.tsx`, `desktop/src/ui/shell/Shell.tsx`, `desktop/src/ui/words/{en,de,es,fr,ja,ko,pt,zh-Hans,zh-Hant}.json`, `desktop/test/sample-state.json`, `desktop/test/devices.test.tsx`, `desktop/test/host.test.ts`
- **Tests added:** `tailscale peers exclude offline and already nearby devices`, `device list shows tailscale peers and deduplicates asleep entries`, `computer device page has a three-dots menu and phone device page does not`, `peer page renders peer metadata, control button, and three-dots menu` in `desktop/test/devices.test.tsx`; `copyControlUrl builds nearby connect call and peersState queries /api/peers` and `expect with copy action delivers grant url once with copy action and polls peers` in `desktop/test/host.test.ts`.
- **Deviations:** Stopped without editing unlisted file `desktop/src/ui/bridge.ts`. `tsc --noEmit` fails at `src/ui/bridge.ts(13,5)` with `TS2741: Property 'peers' is missing in type '{ connection: "starting"; hub: null; nearby: null; status: null; system: null; }' but required in type 'AppState'.` All 68 Bun tests pass (`0 fail`).

## Slice 6 — Retire web/hub browser UI (retry)

- **Files changed:** created `desktop/src/shared/hub/{hub-model,chat-model,link-model,remote-wire,remote-pad,cast-model,folders-model,walkie-model,av-model}.js`; edited `desktop/src/ui/web.ts`, `desktop/src/ui/format.ts`, `desktop/src/main/system.ts`, `tests/hub-av.test.mjs`, `tests/hub-cast.test.mjs`, `tests/hub-chat.test.mjs`, `tests/hub-folders.test.mjs`, `tests/hub-remote.test.mjs`, `tests/hub.test.mjs`, `tests/hub-walkie.test.mjs`, `scripts/minify-web.py`, `linux/src/host/tr_host_hub.c`, `linux/tests/test_host_hub.c`; removed `web/hub/*` (`git rm -r web/hub`).
- **Tests added:** Updated `linux/tests/test_host_hub.c` to verify key-only `/api/hub/*` routes (with `Host` and `Origin` checks preserved to match `desktop/src/main/host.ts`), rejection of missing/wrong key, proxy headers, stale `gd_hub` cookies, and direct listener, `404` on `/api/hub/ticket` even with key+Origin, `404` on `/hub/index.html` and `/hub/enter/abc`, and `tr_host_handle_hub()` returning `false` for non-`/api/hub/` paths. Removed `hub/index.html` fixture creation in `test_host_hub.c`.
- **Deviations:** `tests/site.test.mjs` fails inside `node --experimental-default-type=module --test tests/*.test.mjs` (156 pass, 1 fail) because `site/index.html` still names `2.3.0` (16 occurrences) while `VERSION` is `2.4.0`; `site/index.html` is outside Slice 6 (scheduled for Slice 8). Left Slice 6 unchecked in `master-plan.md` because command 1 exited 1. Also note `tr_host_hub.c` is 157 lines and keeps `TR_LOCAL_KEY_HEADER` (`X-GhostDesk-Local`) and `own_origin(req)` on `POST` as sent by `desktop/src/main/host.ts`.

## Slice 7 — Retire Cairo Wayland panel

- **Files changed:** deleted `linux/src/panel/*`, `linux/tests/test_panel_account.c`, `linux/tests/test_panel_nearby.c`, `linux/tests/test_panel_nearby.h`, `linux/tests/test_panel_rows.c`, `tests/linux/test_linux_panel_smoke_fuzz.py`; edited `linux/CMakeLists.txt`, `linux/src/main.c`, `linux/packaging/deb/build-deb.sh`, `linux/packaging/deb/build-desktop-deb.sh`.
- **Tests added:** None (`test_cli_desktop.c` assertions already checked `gd_desktop_open()` without panel flags or Cairo fallback, so it was left unchanged).
- **Deviations:** `./scripts/build-local-deb.sh` exited with code 8 during full-build CTest because unrelated test #26 `test_mdns` failed (`FAIL: txt_contains(pkt + off, rdlen, "name=Omarchy Box") (linux/tests/test_mdns.c:103)`). All other 65/66 tests passed (including `test_cli_desktop` and `test_host_hub`), and `! ldd linux/build-full/ghostdesk | grep -qiE 'libcairo|libpango|libwayland-cursor'` exited 0. Also note `tests/linux/test_linux_panel_theme_watch.py` remains outside Slice 7's file list. Left Slice 7 unchecked in `master-plan.md`.

## Slice 8 — Docs, site, and ICM sync

- **Files changed:** `icm/docs/roadmap-todos.md`, `icm/docs/features.md`, `icm/docs/history.md`, `icm/_rules/11-stack-adapters.md`, `linux/CONTEXT.md`, `web/CONTEXT.md`, `desktop/CONTEXT.md`, `android/CONTEXT.md`, `site/index.html`, `site/features.html`, `README.md`
- **Tests added:** None (docs/site sync slice).
- **Deviations:** Kept existing Summary table feature names `Native Hub UI & SNI System Tray` and `Desktop App` in `icm/docs/features.md` (documenting Cairo panel and `web/hub/` retirements inside their descriptions and detail sections) so `icm/docs/site-coverage.json` stays matched in `tests/site.test.mjs` without editing an unlisted file.
