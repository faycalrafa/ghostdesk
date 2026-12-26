# Master plan — GhostDesk v2.4.0

- Run slug: `tailscale-android-roadmap` (the archive folder becomes `icm/_archive/runs/2026-12-26-tailscale-android-roadmap/`)
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: auto-approved 2026-12-26 (auto-proceed)

## Goal

Fix Tailscale remote desktop control when `tailscale serve` is unavailable, fix Android-to-Android discovery and pairing (BLE close-by and LAN/hotspot), add "Copy remote desktop URL" (with token attached) to each device's 3-dots menu on Android and Desktop, mark 2.1.0/2.2.0/2.3.0 manual verification done, and ship queued post-2.3.0 roadmap items (Bluetooth HID `PrtSc` + modifier DOM codes, Desktop Tailscale peers, and retiring `web/hub/` and the Cairo Wayland panel). Bump version once to `2.4.0` (`versionCode = 18`).

## Inputs read

- `AGENTS.md`
- `icm/_rules/01-change-pipeline.md`, `icm/_rules/02-auto-plan.md`, `icm/_rules/08-git-and-release.md`, `icm/_rules/09-deployment.md`, `icm/_rules/11-stack-adapters.md`
- `linux/src/host/tr_host_access.c`, `linux/src/nearby/tr_nearby_access.c`, `linux/src/host/tr_host_hub.c`, `linux/src/main.c`, `linux/CMakeLists.txt`, `linux/packaging/deb/build-deb.sh`, `linux/packaging/deb/build-desktop-deb.sh`, `linux/tests/test_peers_auth.c`
- `android/app/src/main/java/com/ghostdesk/android/nearby/{NearbyAccess,BleFinder,BleLink,NearbyBle,NearbyDiscovery}.kt`
- `android/app/src/main/java/com/ghostdesk/android/ui/hub/{HubConnect,DeviceCard,DeviceSheet,HubViewModel,HubScreen}.kt`
- `android/app/src/main/java/com/ghostdesk/android/ui/nearby/BluetoothFind.kt`, `android/app/src/main/java/com/ghostdesk/android/AppNav.kt`
- `android/app/src/main/java/com/ghostdesk/android/remote/{HidKeymap,HidReports}.kt`
- `desktop/src/shared/{state,api}.ts`, `desktop/src/main/{calls,state,main,system}.ts`, `desktop/src/ui/{web.ts,devices/deviceModel.ts,devices/DeviceList.tsx,devices/DevicePage.tsx,shell/Shell.tsx,words/en.json}`
- `icm/docs/roadmap-todos.md`, `.github/workflows/ci.yml`, `.github/workflows/release.yml`

## Slice checklist

Executed top to bottom, one fresh subagent or session per slice (`icm/_rules/01-change-pipeline.md` §4). The executor ticks a box only after that slice's verification passes.

- [x] Slice 1 — Version bump and Tailscale grant fallback
- [x] Slice 2 — Android Tailscale fallback and URL copy
- [x] Slice 3 — Fix Android discovery and pairing
- [x] Slice 4 — Android Bluetooth HID keys
- [x] Slice 5 — Desktop URL copy and Tailscale peers
- [x] Slice 6 — Retire web/hub browser UI
- [x] Slice 7 — Retire Cairo Wayland panel
- [x] Slice 8 — Docs, site, and ICM sync

## Slice 1 — Version bump and Tailscale grant fallback

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `VERSION` | edit | version string `2.4.0` |
| `linux/CMakeLists.txt` | edit | `set(GHOSTDESK_VERSION "2.4.0")` |
| `desktop/package.json` | edit | `"version": "2.4.0"` |
| `android/app/build.gradle.kts` | edit | `versionCode = 18`, `versionName = "2.4.0"` |
| `linux/src/host/tr_host_access.c` | edit | `tr_host_access_grant` |
| `linux/src/nearby/tr_nearby_access.c` | edit | `permit`, `finished_url` |
| `linux/tests/test_peers_auth.c` | edit | `test_access` |
| `linux/tests/test_nearby_access.c` | edit (if asserting old `!via_tailnet` behavior) | check and update only if needed |

**Edit instructions**

1. Update version to `2.4.0` in `VERSION`, `linux/CMakeLists.txt` line 332 (`set(GHOSTDESK_VERSION "2.4.0")`), `desktop/package.json` (`"version": "2.4.0"`), and `android/app/build.gradle.kts` (`versionCode = 18`, `versionName = "2.4.0"`).
2. In `linux/src/host/tr_host_access.c` `tr_host_access_grant()`:
   - Keep `if (ask->via_tailnet && url[0] != '\0') return true;` (Tailscale Serve HTTPS fast path with no direct listener or token).
   - Remove the unconditional `if (ask->via_tailnet) return url[0] != '\0';` so when `ask->via_tailnet && url[0] == '\0'`, execution falls through to format `ask->addr` via `inet_ntop(AF_INET, ...)` and return `tr_host_grants_issue(&host->grants, ask->id, ip, ask->paired, tr_host_now_ms(), out->token) && tr_host_access_listener(host, &out->port)`.
3. In `linux/src/nearby/tr_nearby_access.c`:
   - In `permit()`: change `if (ask->via_tailnet)` to `if (ask->via_tailnet && grant->url[0])` so `grant->port` and `grant->token` are cleared only when a Serve HTTPS URL is being granted.
   - In `finished_url()`: if `via_tailnet && g->url[0]`, return `snprintf(out, cap, "%s", g->url) < (int)cap`; else if `g->port`, format `http://<peer-ip>:<port>/t/<token>` from `getpeername(t->fd)`; else return `g->url[0] && snprintf(out, cap, "%s", g->url) < (int)cap`.
4. In `linux/tests/test_peers_auth.c` `test_access()`:
   - Test `ask_access(host, false, true, &g)` with `host->serve_started == false`: assert it returns `true`, `g.port != 0`, `strlen(g.token) == 64`, `!g.url[0]`, `host->direct_access_only && host->direct_http`. Revoke `STRANGER` and call `tr_host_access_tick(host)` to close `direct_http` before the next assertion.
   - Test `ask_access(host, false, true, &g)` with `host->serve_started == true`: assert it returns `true`, `!g.port`, `!g.token[0]`, `strcmp(g.url, host->ts.url) == 0`, `!host->direct_http`.
   - Keep all existing LAN (`via_tailnet = false`) assertions intact.
5. Inspect `linux/tests/test_nearby_access.c` for any assertion expecting `via_tailnet` without URL to fail; update only if such an assertion exists.

**Do not touch**

- `POST /api/session/unlock`, `linux/src/host/tr_host_grants.c`, `linux/src/host/tr_host_http.c`, `linux/src/tr_tailscale.c`, `site/index.html` (Slice 8).

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_VERSION=2.4.0 -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
ctest --test-dir linux/build-full --output-on-failure -R "^(test_peers_auth|test_nearby_access|test_nearby_routes)$"
node --experimental-default-type=module --test tests/version.test.mjs
```

Pass when: all three commands exit 0 and every matched CTest test and `version.test.mjs` pass.

**Line cap and boundaries**

- `linux/src/host/tr_host_access.c`: ~122 lines (cap 500).
- `linux/src/nearby/tr_nearby_access.c`: ~395 lines (cap 500).
- `linux/tests/test_peers_auth.c`: ~445 lines (cap 500).
- Layer boundaries unchanged.

**Context Sync and rollback**

- Sync: deferred to Slice 8.
- Rollback: `git checkout -- VERSION linux/CMakeLists.txt desktop/package.json android/app/build.gradle.kts linux/src/host/tr_host_access.c linux/src/nearby/tr_nearby_access.c linux/tests/test_peers_auth.c linux/tests/test_nearby_access.c`.

## Slice 2 — Android Tailscale fallback and URL copy

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyAccess.kt` | edit | `requestAccess` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubConnect.kt` | edit | `HubPurpose.CopyUrl`, `formatRemoteDesktopUrl`, `HubConnect.end` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt` | edit | `HubActions.onCopyUrl` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceSheet.kt` | edit | `deviceRows` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubViewModel.kt` | edit | `copyRemoteUrl`, `useGrant` |
| `android/app/src/main/java/com/ghostdesk/android/AppNav.kt` | edit | `itemActions` |
| `android/app/src/sharedTest/java/com/ghostdesk/android/NearbyAccessTest.kt` | edit | add Tailscale `{port, token}` grant test |
| `android/app/src/test/java/com/ghostdesk/android/HubConnectTest.kt` | edit | add `formatRemoteDesktopUrl` and `CopyUrl` tests |
| `android/app/src/test/java/com/ghostdesk/android/DeviceSheetTest.kt` | edit | add `"Copy remote desktop URL"` row test |

**Edit instructions**

1. In `NearbyAccess.kt` `requestAccess()`: replace the `when` block on `parseNearbyGrant(text)` with:
   - `route.tailnet && grant.url.isNotEmpty() -> access.copy(state = NearbyAccessState.GRANTED, url = grant.url)`
   - `grant.port != 0 -> access.copy(state = NearbyAccessState.GRANTED, url = "http://${route.address.hostAddress}:${grant.port}", token = grant.token)`
   - `grant.url.isNotEmpty() -> access.copy(state = NearbyAccessState.GRANTED, url = grant.url)`
   - `else -> failed("invalid")`
2. In `HubConnect.kt`:
   - Add `data object CopyUrl : HubPurpose` inside `sealed interface HubPurpose`.
   - Add `internal fun formatRemoteDesktopUrl(baseUrl: String, token: String): String { val base = baseUrl.trimEnd('/'); return if (token.isNotBlank()) "$base/t/${token.trim()}" else base }`.
   - In `HubConnect.end()`, change `asked.purpose == HubPurpose.View` to `(asked.purpose == HubPurpose.View || asked.purpose == HubPurpose.CopyUrl)` and pass `asked.purpose` instead of hardcoded `HubPurpose.View` to `HubGrant(it, true, asked.purpose)`.
3. In `DeviceCard.kt` `HubActions`, add `val onCopyUrl: (() -> Unit)? = null`.
4. In `DeviceSheet.kt`, import `androidx.compose.material.icons.outlined.ContentCopy` and prepend `actions.onCopyUrl?.let { SheetAction("Copy remote desktop URL", Icons.Outlined.ContentCopy, run = it) }` as the first entry in `deviceRows(actions)`.
5. In `HubViewModel.kt`:
   - Add `fun copyRemoteUrl(machine: SavedMachine)` that builds `val fullUrl = formatRemoteDesktopUrl(machine.baseUrl, machine.token)`, gets `ClipboardManager` from `getApplication<Application>()`, creates `ClipData.newPlainText("GhostDesk URL", fullUrl)`, sets `ClipDescription.EXTRA_IS_SENSITIVE = true` via `PersistableBundle` when `Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU`, calls `setPrimaryClip(clip)`, and calls `postMessage("Copied remote desktop URL for ${machine.name}")`.
   - In `useGrant(grant)`, add `HubPurpose.CopyUrl -> copyRemoteUrl(grant.machine)`.
6. In `AppNav.kt` `itemActions(item)`: set
   ```kotlin
   onCopyUrl = when {
       !item.computer || item.removed -> null
       device != null && (item.own || machine == null) -> { { viewModel.connect.start(item, HubPurpose.CopyUrl) } }
       machine != null -> { { viewModel.open(machine, viewModel::copyRemoteUrl) } }
       else -> null
   }
   ```
7. Update unit tests in `NearbyAccessTest.kt`, `HubConnectTest.kt`, and `DeviceSheetTest.kt` to cover Tailscale `{port, token}` grants, `formatRemoteDesktopUrl` (with token, without token, trailing slash), `HubPurpose.CopyUrl` grant + fallback, and `"Copy remote desktop URL"` appearing first in `deviceRows`.

**Do not touch**

- `NearbyDiscovery.kt`, `BleFinder.kt`, `BleLink.kt`, `NearbyBle.kt` (Slice 3), `HidKeymap.kt`, `HidReports.kt` (Slice 4).

**Verification**

```bash
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest
```

Pass when: exit 0 (`BUILD SUCCESSFUL`).

**Line cap and boundaries**

- All touched Kotlin files stay concise and well under 500 lines (no cap violations).

**Context Sync and rollback**

- Sync: deferred to Slice 8.
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/nearby/NearbyAccess.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/HubConnect.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceSheet.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/HubViewModel.kt android/app/src/main/java/com/ghostdesk/android/AppNav.kt android/app/src/sharedTest/java/com/ghostdesk/android/NearbyAccessTest.kt android/app/src/test/java/com/ghostdesk/android/HubConnectTest.kt android/app/src/test/java/com/ghostdesk/android/DeviceSheetTest.kt`.

## Slice 3 — Fix Android discovery and pairing

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/nearby/BleFinder.kt` | edit | `BlePeer`, `handleResult`, `startScanLocked` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/BleLink.kt` | edit | `dialBleLink`, `connectL2cap` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyBle.kt` | edit | `BLE_CONNECT_RETRY_MS`, `Entry`, `onPeerSeen`, `probe`, `connectBluetooth`, `helloOverBle` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyDiscovery.kt` | edit | `nearbySubnets`, `localInterfaceSubnets`, `NearbyDiscovery` (`MulticastLock`, `registeredName`, `NetworkCallback`, API 34 `watch` & `round`) |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt` | edit | `empty-nearby` item rendering `findNearby()` |
| `android/app/src/main/java/com/ghostdesk/android/ui/nearby/BluetoothFind.kt` | edit | `FindWithoutNetwork` (`hasDevices` parameter) |
| `android/app/src/main/java/com/ghostdesk/android/AppNav.kt` | edit | pass `hasDevices` to `FindWithoutNetwork` |
| `android/app/src/test/java/com/ghostdesk/android/BleHintTest.kt` | edit | verify `BlePeer` default compatibility + `bleShouldConnect` / `BleAd` cases |
| `android/app/src/test/java/com/ghostdesk/android/NearbyDiscoverySubnetsTest.kt` | create | test `localInterfaceSubnets` filtering |

**Edit instructions**

1. In `BleFinder.kt`:
   - Add `val device: BluetoothDevice? = null` to `data class BlePeer`.
   - In `handleResult(result)`, pass `BlePeer(address, ad, result.device)`.
   - In `startScanLocked(leScanner, open)`:
     - When `open` is `true`, pass `null` as the filter list (bypassing broken 128-bit `ServiceData` hardware APCF filter; `handleResult` filters `getServiceData(serviceParcelUuid)` and `BleAd.decode(raw)` in software) and build `ScanSettings` with `setScanMode(ScanSettings.SCAN_MODE_LOW_LATENCY)`, `setCallbackType(ScanSettings.CALLBACK_TYPE_ALL_MATCHES)`, `setMatchMode(ScanSettings.MATCH_MODE_AGGRESSIVE)`.
     - When `open` is `false`, filter with `listOf(ScanFilter.Builder().setServiceUuid(serviceParcelUuid).build())` and `SCAN_MODE_LOW_POWER`.
2. In `BleLink.kt`:
   - Add optional `resolveDevice: (String) -> BluetoothDevice? = { null }` to `dialBleLink` and `connectL2cap`.
   - In `connectL2cap`, resolve the device as: `resolveDevice(route.btAddress)` first; else on `Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU` call `adapter.getRemoteLeDevice(route.btAddress, BluetoothDevice.ADDRESS_TYPE_RANDOM)` (catching `IllegalArgumentException` and falling back to `adapter.getRemoteDevice(route.btAddress)`); else `adapter.getRemoteDevice(route.btAddress)`.
3. In `NearbyBle.kt`:
   - Change `BLE_CONNECT_RETRY_MS` from `30_000L` to `10_000L`.
   - Add `var btDevice: BluetoothDevice? = null` to `Entry`; update it in `onPeerSeen` whenever `peer.device != null`.
   - Pass `resolveDevice = { addr -> peers[addr.uppercase()]?.btDevice }` to `dialBleLink` in `connectBluetooth` and `helloOverBle` (Wait: `peers` is only touched on `worker`; snapshot `val cachedDevice = entry.btDevice` in `probe` and pass `{ cachedDevice }` to `helloOverBle`, and keep a thread-safe `ConcurrentHashMap<String, BluetoothDevice>` `deviceCache` updated on `worker` for `connectBluetooth`).
   - In `probe`, when `helloOverBle` fails, log `AppLog.w(TAG, "BLE probe failed: ${err.javaClass.simpleName}")` (no address/name/secret). When it succeeds with `found`, remove any other `peers` entry whose `value.device?.id == found.id` (evicting rotated RPAs).
4. In `NearbyDiscovery.kt`:
   - Extract pure helper `internal fun localInterfaceSubnets(interfaces: List<InterfaceEntry>): List<NearbySubnet>` (with `internal data class InterfaceEntry(val name: String, val up: Boolean, val loopback: Boolean, val pointToPoint: Boolean, val address: InetAddress, val prefix: Int)`) that accepts entries where `up && !loopback && !pointToPoint && prefix in 1..31 && isLocalAddress(address)` and `name.lowercase()` does not start with any of `listOf("tun", "tap", "tailscale", "wg", "rmnet", "ccmni", "pdp", "clat", "v4-", "dummy")`.
   - In `nearbySubnets(context)`: combine `ConnectivityManager.allNetworks` Wi-Fi/Ethernet addresses with `localInterfaceSubnets(...)` read from `NetworkInterface.getNetworkInterfaces()`.
   - Add `syncMulticastLock()` acquiring `MulticastLock` whenever `announced != null || browser != null` and releasing only when both are null.
   - Track `private var registeredName: String? = null` set in `onServiceRegistered(info)` and cleared on unregister; skip both `"GhostDesk $ownId"` and `registeredName` in `onFound()`.
   - Register a `ConnectivityManager.NetworkCallback` (requesting `TRANSPORT_WIFI` and `TRANSPORT_ETHERNET`, guarded by `attempt`) while announcing or browsing; on `onAvailable`, `onLinkPropertiesChanged`, and `onLost`, schedule a debounced (800 ms) restart on `worker` that re-registers if announcing and restarts discovery if browsing (cancelling any pending restart future). Unregister callback when both stop.
   - In API 34+ `watch()` `onServiceLost()`: remove `key` from `found`, call `unwatch(entry)`, and call `publish()`.
   - In `round()`: on API 34+, if `!reachable || entry.device == null`, call `unwatch(entry)` before `resolve(key)` so stalled resolutions re-register their callback.
5. In `HubScreen.kt` and `BluetoothFind.kt` and `AppNav.kt`:
   - In `HubScreen.kt`: always include the `empty-nearby` item rendering `NearbyEmpty` (only when `groups.isNotEmpty() && groups.none { g -> g.items.any { it.device != null } }`) and `findNearby()` below the device list so users can turn on Bluetooth / see BLE status even when Tailscale computers are listed.
   - In `BluetoothFind.kt`: add `hasDevices: Boolean = false` to `FindWithoutNetwork`; if `on && status == BleStatus.READY && hasDevices`, return without rendering.
   - In `AppNav.kt`: pass `hasDevices = groups.any { g -> g.items.any { it.device != null } }` to `FindWithoutNetwork`.
6. Create `android/app/src/test/java/com/ghostdesk/android/NearbyDiscoverySubnetsTest.kt` verifying hotspot (`ap0`, `wlan1`, `192.168.43.1/24`), LAN (`wlan0`, `192.168.1.10/24`), and rejection of `tun1`, `tailscale0`, `rmnet_data2`, loopback, point-to-point, down interfaces, and `/32`.

**Do not touch**

- `NearbyAccess.kt`, `HidKeymap.kt`, `HidReports.kt`, `NearbyServices.kt`, `LinkService.kt`.

**Verification**

```bash
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug
```

Pass when: exit 0 (`BUILD SUCCESSFUL`).

**Line cap and boundaries**

- Keep `NearbyDiscovery.kt` <= 500 lines (currently 391; extract `localInterfaceSubnets` concisely so total stays <= 465 lines).
- `BleFinder.kt` ~260, `BleLink.kt` ~225, `NearbyBle.kt` ~260, `HubScreen.kt` ~255, `BluetoothFind.kt` ~105.

**Context Sync and rollback**

- Sync: deferred to Slice 8.
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/nearby/{BleFinder,BleLink,NearbyBle,NearbyDiscovery}.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt android/app/src/main/java/com/ghostdesk/android/ui/nearby/BluetoothFind.kt android/app/src/main/java/com/ghostdesk/android/AppNav.kt && rm -f android/app/src/test/java/com/ghostdesk/android/NearbyDiscoverySubnetsTest.kt`.

## Slice 4 — Android Bluetooth HID keys

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/remote/HidKeymap.kt` | edit | `RIGHT_CTRL`, `RIGHT_SHIFT`, `RIGHT_ALT`, `RIGHT_META`, `CODES`, `MODIFIER_CODES`, `code` |
| `android/app/src/main/java/com/ghostdesk/android/remote/HidReports.kt` | edit | `keyboard` |
| `android/app/src/test/java/com/ghostdesk/android/HidReportsTest.kt` | edit | add `PrintScreen`, modifier DOM codes, and zero-usage filtering tests |

**Edit instructions**

1. In `HidKeymap.kt`:
   - Add constants `const val RIGHT_CTRL = 0x10`, `const val RIGHT_SHIFT = 0x20`, `const val RIGHT_ALT = 0x40`, `const val RIGHT_META = 0x80`.
   - Add `put("PrintScreen", 0x46)` to `CODES`.
   - Add `private val MODIFIER_CODES = mapOf("ControlLeft" to CTRL, "ShiftLeft" to SHIFT, "AltLeft" to ALT, "MetaLeft" to META, "ControlRight" to RIGHT_CTRL, "ShiftRight" to RIGHT_SHIFT, "AltRight" to RIGHT_ALT, "MetaRight" to RIGHT_META)`.
   - In `code(domCode: String, mods: Int)`: compute `heldMods` from `mods`; check `MODIFIER_CODES[domCode]?.let { return HidKey(0, it or heldMods) }`; otherwise look up `CODES[domCode]` and return `HidKey(usage, heldMods)`.
2. In `HidReports.kt` `keyboard(modifiers: Int, usages: List<Int>)`: change `usages.take(6)` to `usages.filter { it != 0 }.take(6)`.
3. In `HidReportsTest.kt`: add unit tests asserting `HidKeymap.code("PrintScreen", 0) == HidKey(0x46, 0)`, each of the 8 modifier DOM codes maps to `usage == 0` with its matching modifier bit, and `HidReports.keyboard(HidKeymap.SHIFT, listOf(0, 0x1A))` places `0x1A` at byte 2 and `0` at bytes 3..7.

**Do not touch**

- `BluetoothRemote.kt`, `RemoteWire.kt`, `KeyRows.kt`.

**Verification**

```bash
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8
```

Pass when: exit 0 (`BUILD SUCCESSFUL`).

**Line cap and boundaries**

- `HidKeymap.kt` ~118 lines, `HidReports.kt` ~115 lines.

**Context Sync and rollback**

- Sync: deferred to Slice 8.
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/remote/{HidKeymap,HidReports}.kt android/app/src/test/java/com/ghostdesk/android/HidReportsTest.kt`.

## Slice 5 — Desktop URL copy and Tailscale peers

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `desktop/src/shared/state.ts` | edit | `TailscalePeer`, `AppState.peers` |
| `desktop/src/shared/api.ts` | edit | `HostCalls.copyControlUrl`, `SystemCalls.openPeer`, `SystemCalls.copyPeerUrl` |
| `desktop/src/main/calls.ts` | edit | `BUILDERS.copyControlUrl`, `peersState` |
| `desktop/src/main/state.ts` | edit | `expected` map, `expect(access, action)`, `granted(url, action)`, `PEERS_MS` polling |
| `desktop/src/main/main.ts` | edit | `SYSTEM.openPeer`, `SYSTEM.copyPeerUrl`, `copyControlUrl` handler, `granted` handler |
| `desktop/src/ui/devices/deviceModel.ts` | edit | `tailscalePeers` |
| `desktop/src/ui/devices/DeviceList.tsx` | edit | `Tailscale` section and `Asleep` deduplication |
| `desktop/src/ui/devices/DevicePage.tsx` | edit | 3-dots `Menu` with Copy remote desktop URL, `PeerPage` |
| `desktop/src/ui/bridge.ts` | edit | add `peers: []` to initial `AppState` |
| `desktop/src/ui/shell/Shell.tsx` | edit | `DevicesPart` handling `ts:<id>` |
| `desktop/src/ui/words/{en,de,es,fr,ja,ko,pt,zh-Hans,zh-Hant}.json` | edit | add `desk.tailscalePeers`, `desk.copyControlUrl`, `desk.copyingUrl`, `desk.peerReady`, `desk.peerPathDirect`, `desk.peerPathRelay` (use existing keys where applicable) |
| `desktop/test/devices.test.tsx` | edit | tests for `tailscalePeers`, `DevicePage` menu, `PeerPage` |
| `desktop/test/host.test.ts` | edit | tests for `copyControlUrl`, `expect(..., 'copy')`, `peersState` |

**Edit instructions**

1. In `desktop/src/shared/state.ts`:
   - Export `interface TailscalePeer { id: string; name: string; dns: string; os: string; url: string; deviceType: string; available: boolean; canWake: boolean; viewing: boolean; latencyMs?: number; networkPath?: string; lastSeen?: string; }`.
   - Add `peers: TailscalePeer[];` to `AppState`.
2. In `desktop/src/shared/api.ts`:
   - Add `copyControlUrl: (id: string) => { access: string };` to `HostCalls`.
   - Add `openPeer: (id: string) => void;` and `copyPeerUrl: (id: string) => void;` to `SystemCalls`.
3. In `desktop/src/main/calls.ts`:
   - Add `copyControlUrl: (device) => nearby('connect', { id: id(device) }),` to `BUILDERS`.
   - Export `const peersState = (): HostCall => ({ path: '/api/peers', method: 'GET', timeoutMs: 10_000 });`.
4. In `desktop/src/main/state.ts`:
   - Initialize `peers: []` in `state`.
   - Change `expected` from `Set<string>` to `Map<string, 'open' | 'copy'>`. Update `expect(access: string, action: 'open' | 'copy' = 'open')` and `granted?: (url: string, action: 'open' | 'copy') => void`.
   - In `withoutAddresses()`: when `rest.state !== 'waiting'`, retrieve `const action = expected.get(rest.id); expected.delete(rest.id);` and if `action && rest.state === 'granted' && url`, call `granted(url, action)`.
   - Add `const PEERS_MS = 15_000;` and poll `get(peersState(), life.signal)` (only when `seen && state.connection === 'up'`, setting `change({ peers })` when `Array.isArray(peers)` and ignoring errors).
5. In `desktop/src/main/main.ts`:
   - In `answer()`: handle `name === 'connect'` with `follower?.expect(access, 'open')` and `name === 'copyControlUrl'` with `follower?.expect(access, 'copy')`.
   - In `open()` `granted(url, action)`: if `action === 'open'` call `browse(url)`; if `action === 'copy'` validate with `webAddress(url)` and call `clipboard.writeText(safe)`.
   - In `SYSTEM`: add `openPeer(id)` and `copyPeerUrl(id)` looking up `peer` in `follower?.state.peers` by `typeof id === 'string' && p.id === id`, validating `peer.url` with `webAddress()`, then calling `browse(url)` or `clipboard.writeText(url)`.
6. In `desktop/src/ui/devices/deviceModel.ts`:
   - Export `tailscalePeers(peers: TailscalePeer[], devices: Known[], nearby: NearbyState | null): TailscalePeer[]`: return peers with `p.available === true` that do NOT match any nearby device (checking case-insensitive match of `p.name`, `p.dns`, or first label of `p.dns` against `d.name`, or `p.dns`/`p.url` host against `nearby?.devices[i].tailnetAddress`).
7. In `desktop/src/ui/devices/DeviceList.tsx`:
   - Render online non-nearby Tailscale peers under a `Tailscale` section (`t('desk.tailscalePeers')`) with row click `go({ device: `ts:${peer.id}` })` and status line showing OS/latency/networkPath.
   - Deduplicate `status?.wakeablePeers` against `devices` and online `tailscalePeers` in `Asleep`.
8. In `desktop/src/ui/devices/DevicePage.tsx` and `Shell.tsx`:
   - In `DevicePage.tsx`: add a 3-dots `Menu` (using existing `../parts/Menu.tsx`) in `PageHead` for computers (`device.type !== 'phone'`) with item `t('desk.copyControlUrl')` calling `act('copyControlUrl', device.id)` and `say(t('desk.copyingUrl', { name }))`.
   - Export `PeerPage({ peer })` showing `Tile` (`computer`), peer `name`, status line (OS, `networkPath`, `latencyMs`), **Control** action tile (`act('openPeer', peer.id)`), and 3-dots `Menu` with `t('desk.copyControlUrl')` (`act('copyPeerUrl', peer.id)` -> `say(t('desk.copied'))`).
   - In `Shell.tsx` `DevicesPart`: if `place.device.startsWith('ts:')`, find matching `peer` in `app.peers` and render `<PeerPage peer={peer} />` (keeping `DeviceList` selected state matched).
9. Update all 9 `desktop/src/ui/words/*.json` files with the new `desk.*` keys (keep keys identical across all 9 locales so `words.test.ts` passes).
10. Update `desktop/test/devices.test.tsx` and `desktop/test/host.test.ts` (and `desktop/test/sample-state.json` if it checks `AppState` shape) to cover `peers`, `tailscalePeers`, `copyControlUrl`, `expect(..., 'copy')`, and `PeerPage`.

**Do not touch**

- `desktop/src/main/host.ts`, `web/hub/` (Slice 6), `linux/src/panel/` (Slice 7).

**Verification**

```bash
(cd desktop && bun run types && bun test && bun run build)
```

Pass when: exit 0 and all Bun tests pass.

**Line cap and boundaries**

- Keep every touched `.ts`/`.tsx` file <= 500 lines. Renderer must never read `host.ts`, local key, or grant tokens.

**Context Sync and rollback**

- Sync: deferred to Slice 8.
- Rollback: `git checkout -- desktop/`.

## Slice 6 — Retire web/hub browser UI

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `desktop/src/shared/hub/{hub-model,chat-model,link-model,remote-wire,remote-pad,cast-model,folders-model,walkie-model}.js` | create (moved from `web/hub/`) | pure model modules |
| `desktop/src/shared/hub/av-model.js` | create (extracted from `web/hub/av.js`) | `avChoices`, `avSession` |
| `desktop/src/ui/web.ts` | edit | update imports from `../../../web/hub/*` to `../shared/hub/*` |
| `desktop/src/ui/format.ts` | edit | update `folders-model.js` import to `../shared/hub/folders-model.js` |
| `desktop/src/main/system.ts` | edit | update `chat-model.js` import to `../shared/hub/chat-model.js` |
| `tests/hub*.test.mjs` | edit | update imports to `../desktop/src/shared/hub/*` |
| `web/hub/*` | delete | remove entire `web/hub/` directory |
| `scripts/minify-web.py` | edit | remove `hub.js` esbuild bundling block |
| `linux/src/host/tr_host_hub.c` | edit | remove tickets/cookies/`/hub/*` serving; require loopback + `X-Local-Key` on `/api/hub/*` |
| `linux/tests/test_host_hub.c` | edit | test key-only `/api/hub/*` and rejection of `/api/hub/ticket` and `/hub/index.html` |

**Edit instructions**

1. Read `desktop/src/main/host.ts` first to confirm the exact headers it sends on `GET`/`POST /api/hub/*` (specifically whether it sends `Origin` on `POST`!). Do NOT break `desktop/src/main/host.ts` requests.
2. Copy the 8 pure JS model files (`hub-model.js`, `chat-model.js`, `link-model.js`, `remote-wire.js`, `remote-pad.js`, `cast-model.js`, `folders-model.js`, `walkie-model.js`) from `web/hub/` to `desktop/src/shared/hub/`. Create `desktop/src/shared/hub/av-model.js` containing only the pure exported `avChoices` and `avSession` functions (and any pure constants they use, zero DOM code) from `web/hub/av.js`.
3. Update imports in `desktop/src/ui/web.ts`, `desktop/src/ui/format.ts`, `desktop/src/main/system.ts`, and every `tests/hub*.test.mjs` file to point to `desktop/src/shared/hub/...` (`av-model.js` for `avChoices`/`avSession`). Leave `web/i18n/hub/*.json` intact.
4. Remove the entire `web/hub/` directory (`git rm -r web/hub`).
5. In `scripts/minify-web.py`, remove lines 555–567 (the `hub.js` esbuild bundling block). Keep the `web/i18n/hub/*.json` pack loading untouched.
6. In `linux/src/host/tr_host_hub.c`:
   - Remove `tickets[]`, `cookies[]`, `secret_t`, `mint()`, `match()`, `has_cookie()`, `handle_ticket()`, `handle_enter()`, `page_file()`, and `/hub/*` static serving. Keep `tr_host_hub_t` (or a minimal stub/struct) so `tr_host_hub_new()`/`tr_host_hub_free()` stay ABI-compatible with `tr_host.c` without extra edits.
   - `tr_host_handle_hub()` returns `false` unless `strncmp(req->path, "/api/hub/", 9) == 0`.
   - Enforce `from_here(host, req, is_direct_req) && has_key(host, req)` and keep `own_origin(req)` on `POST` (since `desktop/src/main/host.ts` sends `Origin`).
   - Keep `GET /api/hub/state`, `GET /api/hub/screen/picture/<ch>`, `POST /api/hub/prompt`, `POST /api/hub/friend`, `POST /api/hub/<service>/<action>`; return 404 for `POST /api/hub/ticket`.
7. Update `linux/tests/test_host_hub.c` to verify key-only access succeeds for `/api/hub/state`, `/api/hub/screen/picture/<ch>`, `/api/hub/prompt`, `/api/hub/friend`, `/api/hub/echo/say`, while missing/wrong key, proxy headers, direct port, `/api/hub/ticket`, and `/hub/index.html` are rejected or not handled by hub.

**Do not touch**

- `web/i18n/hub/*.json`, `linux/src/panel/` (Slice 7), `desktop/src/main/host.ts`.

**Verification**

```bash
node --experimental-default-type=module --test tests/*.test.mjs
(cd desktop && bun run types && bun test && bun run build)
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -R "^test_host_hub$"
```

Pass when: all three commands exit 0.

**Line cap and boundaries**

- `linux/src/host/tr_host_hub.c`: shrinks from 283 to ~140 lines.
- `desktop/src/shared/hub/*.js`: all well under 500 lines.

**Context Sync and rollback**

- Sync: deferred to Slice 8.
- Rollback: `git checkout -- web/hub/ desktop/src/ui/web.ts desktop/src/main/system.ts tests/hub*.test.mjs scripts/minify-web.py linux/src/host/tr_host_hub.c linux/tests/test_host_hub.c && rm -rf desktop/src/shared/hub`.

## Slice 7 — Retire Cairo Wayland panel

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/panel/` | delete | entire directory |
| `linux/tests/test_panel_account.c`, `linux/tests/test_panel_nearby.c`, `linux/tests/test_panel_nearby.h`, `linux/tests/test_panel_rows.c` | delete | panel unit tests |
| `tests/linux/test_linux_panel_smoke_fuzz.py` | delete | panel smoke/fuzz test |
| `linux/CMakeLists.txt` | edit | remove `src/panel/*.c`, `test_panel_*`, and panel-only Cairo/Pango/cursor checks; keep `GHOSTDESK_ENABLE_HUB_UI` as full/headless toggle |
| `linux/src/main.c` | edit | remove `#include "panel/tr_panel.h"`, panel flags, simplify `cmd_panel()` to launch `ghostdesk-desktop` |
| `linux/tests/test_cli_desktop.c` | edit | update for simplified `gd_desktop_open` (no Cairo fallback) |
| `linux/packaging/deb/build-deb.sh` | edit | remove `libwayland-cursor0, libcairo2, libpango-1.0-0, libpangocairo-1.0-0` from full `DLOPEN_DEPENDS`; check both full & headless for no Cairo/Pango links |
| `linux/packaging/deb/build-desktop-deb.sh` | edit | remove mentions of retired built-in panel |

**Edit instructions**

1. Delete `linux/src/panel/`, `linux/tests/test_panel_account.c`, `linux/tests/test_panel_nearby.c`, `linux/tests/test_panel_nearby.h`, `linux/tests/test_panel_rows.c`, and `tests/linux/test_linux_panel_smoke_fuzz.py`.
2. In `linux/CMakeLists.txt`:
   - Remove all `src/panel/*.c` entries from both the main binary target and test targets.
   - Remove `test_panel_*` test targets.
   - Keep `option(GHOSTDESK_ENABLE_HUB_UI "Build full host (ON) or headless CLI (OFF)" ON)` so existing scripts/workflows keep working; when `OFF`, define `GHOSTDESK_HEADLESS_ONLY=1` as before.
   - Remove Cairo/Pango/`wayland-cursor` `pkg_check_modules` or link lines only if no remaining non-panel file uses them (verify with `git grep -n "cairo\|pango\|wl_cursor" linux/src/`).
3. In `linux/src/main.c`:
   - Remove `#include "panel/tr_panel.h"`.
   - Simplify `cmd_panel(int argc, char **argv)`: discard unused args (`(void)argc; (void)argv;`), call `gd_desktop_open(GD_DESKTOP_PROGRAM);`, and if it returns print `"GhostDesk desktop app (ghostdesk-desktop) is not installed. Install ghostdesk-desktop or run 'ghostdesk up'.\n"` to `stderr` and return `1`.
   - Remove `--render-preview` dispatch from `main()` and update `print_help()` so `ghostdesk panel` says `"Open the GhostDesk desktop app (ghostdesk-desktop)"`.
4. Update `linux/tests/test_cli_desktop.c` if any assertion relies on panel-specific flags or Cairo fallback.
5. In `linux/packaging/deb/build-deb.sh`:
   - Remove `libwayland-cursor0, libcairo2, libpango-1.0-0, libpangocairo-1.0-0,` from the full package `DLOPEN_DEPENDS`.
   - Extend the `ldd` check so both `full` and `headless` reject `libcairo|libpango|libwayland-cursor`.
6. In `linux/packaging/deb/build-desktop-deb.sh`: update the comment/description so it states `ghostdesk-desktop` is the desktop UI for GhostDesk (no mention of the retired built-in panel).

**Do not touch**

- `linux/src/cli_desktop.c`, `.github/workflows/*.yml`, `scripts/build-local-deb.sh`.

**Verification**

```bash
./scripts/build-local-deb.sh
! ldd linux/build-full/ghostdesk | grep -qiE 'libcairo|libpango|libwayland-cursor'
```

Pass when: both commands exit 0 (full + headless configure, build, CTest pass, `.deb` packages built, and zero Cairo/Pango/wayland-cursor links in `ghostdesk`).

**Line cap and boundaries**

- `linux/src/main.c` shrinks further; no new files exceed 500 lines.

**Context Sync and rollback**

- Sync: deferred to Slice 8.
- Rollback: `git checkout -- linux/src/panel/ linux/tests/test_panel_* tests/linux/test_linux_panel_smoke_fuzz.py linux/CMakeLists.txt linux/src/main.c linux/tests/test_cli_desktop.c linux/packaging/deb/build-deb.sh linux/packaging/deb/build-desktop-deb.sh`.

## Slice 8 — Docs, site, and ICM sync

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `icm/docs/roadmap-todos.md` | edit | mark 2.1.0, 2.2.0, 2.3.0 verification done; add `## Released — 2.4.0` |
| `icm/docs/features.md` | edit | document new/changed/retired features |
| `icm/docs/history.md` | edit | prepend `v2.4.0` entry |
| `icm/_rules/11-stack-adapters.md` | edit | layers, routes, commands (no Cairo panel, no `web/hub/`, key-only `/api/hub/*`, `desktop/src/shared/hub/`) |
| `linux/CONTEXT.md`, `web/CONTEXT.md`, `desktop/CONTEXT.md`, `android/CONTEXT.md` | edit | update module context for 2.4.0 changes |
| `site/index.html`, `site/features.html`, `README.md` | edit | update version fallback, What's New, features, and downloads to `2.4.0` |

**Edit instructions**

1. In `icm/docs/roadmap-todos.md`: update 2.1.0, 2.2.0, and 2.3.0 sections to state manual/real-device verification is done; add `## Released — 2.4.0` listing Tailscale remote desktop grant fallback, Android-to-Android BLE & LAN/hotspot discovery/pairing fixes, Copy remote desktop URL (with token attached) in 3-dots menus, Bluetooth HID `PrtSc` + modifier DOM codes, Desktop Tailscale peers, and retirement of Cairo panel and `web/hub/`. Keep `Later — Streaming speed` and TODOs 1–3.
2. In `icm/docs/features.md`: document every new, changed, and retired feature and its purpose per `icm/_rules/12-feature-catalog.md`.
3. In `icm/docs/history.md`: prepend a concise `2026-12-26 — GhostDesk v2.4.0` entry.
4. In `icm/_rules/11-stack-adapters.md` and `linux/CONTEXT.md`, `web/CONTEXT.md`, `desktop/CONTEXT.md`, `android/CONTEXT.md`: update layers, API routes (`/api/hub/*` loopback + `X-Local-Key` only, no tickets/cookies/`/hub/*`), removed Cairo panel & `web/hub/`, `desktop/src/shared/hub/` model path, Tailscale grant fallback, Android `Copy remote desktop URL`, Bluetooth HID `PrintScreen` + 8 modifier DOM codes, and `localInterfaceSubnets`.
5. In `site/index.html`, `site/features.html`, and `README.md`: update version (`2.4.0`), What's New highlights, features, and asset references so `tests/site.test.mjs` and `tests/version.test.mjs` pass.

**Do not touch**

- Application source code.

**Verification**

```bash
python3 -I icm/_tools/links.py
python3 -I icm/_tools/check_caps.py
python3 -I icm/_tools/check_icm.py
node --experimental-default-type=module --test tests/*.test.mjs
```

Pass when: all four commands exit 0 with 0 broken links, 0 cap violations, 0 ICM violations, and all JS tests passing.

**Line cap and boundaries**

- Keep `site/index.html` and `site/features.html` within cap limits if checked by `check_caps.py`.

**Context Sync and rollback**

- Sync: this slice IS the Context Sync slice.
- Rollback: `git checkout -- icm/docs/roadmap-todos.md icm/docs/features.md icm/docs/history.md icm/_rules/11-stack-adapters.md linux/CONTEXT.md web/CONTEXT.md desktop/CONTEXT.md android/CONTEXT.md site/index.html site/features.html README.md`.

## Final gated step (irreversible — fresh explicit approval required)

- [ ] Push `main` to `origin`
- [ ] Tag and publish `v2.4.0` (watching CI / Release / Pages until green)
- [ ] Install `ghostdesk` + `ghostdesk-desktop` 2.4.0 locally and install the signed APK on Pixel 5

## Risks

- Opening `direct_access_only` over Tailscale when `tailscale serve` is unavailable exposes a temporary HTTP listener on `0.0.0.0:<direct_port>` only for the duration of the IP-bound 64-hex grant token; it closes automatically on `tr_host_access_tick` when grants expire or are revoked.
- Disabling hardware APCF filter in Android BLE foreground scanning slightly increases CPU wakeups while the app is open, mitigated by `SCAN_MODE_LOW_POWER` + Service UUID filter in the background.
- Removing `web/hub/` and Cairo panel removes fallback UIs; `ghostdesk-desktop` is the single desktop UI going forward.
- Grant tokens copied to the clipboard on Android are marked `EXTRA_IS_SENSITIVE` (API 33+); on Desktop they are copied inside the Electron main process without ever entering renderer state.
