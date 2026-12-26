# Specification — GhostDesk v2.4.0 (Tailscale grant fallback, Android discovery/pairing, URL copy, roadmap items)

- Status: auto-approved 2026-12-26 (auto-proceed)

## Goal

Fix Tailscale remote desktop control when `tailscale serve` is unavailable, fix Android-to-Android discovery and pairing (both close-by BLE and same-network mDNS/hotspot), add "Copy remote desktop URL" (with token attached) to each device's 3-dots menu on Android and Desktop, mark 2.1.0/2.2.0/2.3.0 manual verification done, and ship the queued post-2.3.0 roadmap items: Bluetooth HID `PrtSc` + Generic gamepad `Shift`/`Ctrl`/`Alt`/`Meta`, Tailscale peers not in nearby devices in the Desktop app, and retiring the Cairo Wayland panel and `web/hub/` browser UI.

## Requirements

1. **Tailscale remote desktop fallback:** On Linux hosts, when a nearby device asks to control this computer over Tailscale (`ask->via_tailnet == true`) and `tailscale serve` is unavailable (`url[0] == '\0'`), issue a standard IP-bound 64-hex grant token and open the `direct_access_only` listener so the requesting device receives `{port, token}` and opens `http://<tailnet-ip>:<port>/t/<token>`. When `tailscale serve` is active (`url[0] != '\0'`), keep returning the Serve HTTPS URL with no port/token. Android accepts `{port, token}` on Tailscale routes.
2. **Copy remote desktop URL (with token attached):**
   - Android: each computer card's 3-dots sheet (`DeviceSheet`) offers "Copy remote desktop URL" as the first action row. For nearby paired/unpaired computers it requests a grant via `HubPurpose.CopyUrl` and copies `<baseUrl>/t/<token>` (or `<baseUrl>` if tokenless) to the clipboard marked `ClipDescription.EXTRA_IS_SENSITIVE` on API 33+. For saved-only computers it probes the best address and copies `<baseUrl>/t/<token>` (or `<baseUrl>`).
   - Desktop: `DevicePage` for computers has a 3-dots menu offering "Copy remote desktop URL" (requesting a grant via `copyControlUrl`, copied directly inside the Electron main process so grant tokens never reach renderer state). `PeerPage` for non-nearby Tailscale peers offers "Copy remote desktop URL" for the peer's URL.
3. **Android-to-Android discovery and pairing fixes:**
   - BLE foreground/brief scanning bypasses broken 128-bit `ServiceData` hardware APCF filters and filters in software, while background scanning uses `setServiceUuid`.
   - `BlePeer` retains `BluetoothDevice` and `connectL2cap` prefers it (falling back to `getRemoteLeDevice(..., ADDRESS_TYPE_RANDOM)` on API 33+ and then `getRemoteDevice`). Probe retries drop from 30 s to 10 s, dead rotated RPAs are evicted on successful probe of the same device id, and probe failures are logged.
   - `NearbyDiscovery` holds `MulticastLock` while announcing or browsing, skips its own registered NSD name, restarts registration/discovery cleanly on Wi-Fi/Ethernet network changes (800 ms debounce), removes and unwatches lost API 34+ services so rediscovery works, re-watches stalled/unreachable API 34+ entries in `round()`, and detects local/hotspot IPv4 subnets via `NetworkInterface` alongside `ConnectivityManager`.
   - `HubScreen` renders `findNearby()` below the device list even when other devices (e.g. Tailscale computers) are present; `FindWithoutNetwork` hides itself only when Bluetooth is enabled, `READY`, and devices are already listed.
4. **Bluetooth HID `PrtSc` and modifiers:** `HidKeymap` maps `PrintScreen` (`0x46`) and all 8 modifier DOM codes (`ControlLeft`/`Right`, `ShiftLeft`/`Right`, `AltLeft`/`Right`, `MetaLeft`/`Right`) with `usage = 0`. `HidReports.keyboard` ignores `0` usages so modifiers combine cleanly with normal keys.
5. **Desktop app Tailscale peers:** Poll `/api/peers` every 15 s while visible, show online non-nearby Tailscale peers in a `Tailscale` section deduplicated against nearby devices, and render a `PeerPage` with `Control` and 3-dots `Copy remote desktop URL`.
6. **Retire `web/hub/` browser UI:** Move the 8 pure model JS files from `web/hub/` and extract `avChoices`/`avSession` from `web/hub/av.js` into `desktop/src/shared/hub/` (keeping `web/i18n/hub/*.json` because `desktop/src/ui/i18n.ts` loads `hub.*` strings from there). Delete `web/hub/`, drop the `hub.js` esbuild step in `scripts/minify-web.py`, and tighten `linux/src/host/tr_host_hub.c` to serve only `/api/hub/*` authenticated by loopback + `X-Local-Key` (no tickets, cookies, or `/hub/*` static files).
7. **Retire Cairo Wayland panel:** Delete `linux/src/panel/`, `linux/tests/test_panel_*`, and `tests/linux/test_linux_panel_smoke_fuzz.py`. Remove panel sources/tests from `linux/CMakeLists.txt`, keeping `GHOSTDESK_ENABLE_HUB_UI` as the compatibility flag for full vs headless builds. Simplify `cmd_panel()` in `linux/src/main.c` to launch `ghostdesk-desktop` or print an install hint and return `1`. Remove Cairo/Pango/wayland-cursor `DLOPEN_DEPENDS` from `linux/packaging/deb/build-deb.sh` and update `build-desktop-deb.sh` description.
8. **Mark manual verification done and sync docs/site:** Mark 2.1.0, 2.2.0, and 2.3.0 manual verification done in `icm/docs/roadmap-todos.md`, bump version once to `2.4.0` (`versionCode = 18`), and update `icm/docs/features.md`, `icm/docs/history.md`, `icm/_rules/11-stack-adapters.md`, affected `CONTEXT.md` files, `site/index.html`, `site/features.html`, and `README.md`.

## Edge cases

- `tailscale serve` active vs unavailable/failing (`url[0] != '\0'` vs `url[0] == '\0'`).
- Copying a URL when a device has no token (e.g. Tailscale Serve HTTPS URL): copy bare URL without trailing `/t/`.
- Copying a URL when a nearby request fails with `unreachable`/`connection`/`timeout`/`unavailable` on a saved computer: fall back to the saved computer's best address while keeping `HubPurpose.CopyUrl`.
- Android clipboard token sensitivity: mark `EXTRA_IS_SENSITIVE` on API 33+.
- Desktop renderer isolation: grant tokens stay strictly in the Electron main process and never enter `AppState` or IPC replies.
- Hotspot / tethering subnets without `ConnectivityManager` Wi-Fi transport: include local non-VPN, non-cellular, non-loopback IPv4 `NetworkInterface` subnets (`prefix in 1..31`).
- BLE rotated RPA: evict older `peers` entries matching the same discovered device id after a successful probe.
- NSD self-discovery: skip both `"GhostDesk $ownId"` and the actual registered service name reported by Android.
- `web/i18n/hub/*.json` must remain intact for Desktop i18n when `web/hub/` is deleted.
- `desktop/src/main/host.ts` must continue authenticating against `/api/hub/*` after ticket/cookie removal.
- Security invariants preserved: `POST /api/session/unlock` untouched; grant tokens remain 256-bit random, IP-bound to `ask->addr`, auto-expiring, revoked on unpair/account change, never logged; `/api/hub/*` remains loopback-only + `X-Local-Key`.

## Out of scope

- Streaming speed (latency measurement, FEC, shorter buffers — separate measurement-first run).
- Windows host and panel (paused by owner request).
- TODO 1 (Cloud Run gRPC signaling broker).
- TODO 2 (SDDM greeter DRM/KMS capture).
- Dropping a file onto the desktop background itself (Nearby Step 4).

## Acceptance

- Full verification suite from `icm/_rules/11-stack-adapters.md` passes (`tests/*.test.mjs`, `tests/web_smoke.py`, Linux CTest + `test_mdns`, TailRTC CTest, Desktop types/tests/build/deb check, Android `testDebugUnitTest`, `lintDebug`, `minifyReleaseWithR8`).
- `python3 -I icm/_tools/links.py`, `python3 -I icm/_tools/check_caps.py`, and `python3 -I icm/_tools/check_icm.py --require-clean-specs` exit 0 with 0 violations.
- `ldd linux/build-full/ghostdesk` has no `libcairo`, `libpango`, or `libwayland-cursor`.
- Version is `2.4.0` across `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts` (`versionCode = 18`), and `site/index.html`.
