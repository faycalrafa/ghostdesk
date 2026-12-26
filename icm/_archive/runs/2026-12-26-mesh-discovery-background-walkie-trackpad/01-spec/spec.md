# Spec — Mesh Peer Discovery, Always-Online Background Service, Walkie-Talkie Notification Reply, BLE Scan Nearby, Trackpad Default (v2.5.0)

Status: auto-approved 2026-12-26 (auto-proceed)
Run: `2026-12-26-mesh-discovery-background-walkie-trackpad`

## Goal

Ensure GhostDesk devices reliably discover each other across both LAN and Tailscale without requiring a direct peer table or mDNS multicast, keep Android devices visible and online in the background when "Ready to receive" is enabled, let users reply in an active Walkie-Talkie session directly from the notification without leaving their screen, expose a "Scan nearby" action with BLE enabled by default, and default the web viewer pointer mode to Trackpad (virtual mouse hidden).

## Observable requirements

1. **Mesh peer discovery & multi-IP sharing (Linux + Android):**
   - Devices advertise all non-loopback local LAN IPv4s and their Tailscale IPv4 (`100.64.0.0/10`) in optional `ips` on `hello`, and share verified online peers in optional `peers: [{"port": p, "ips": [...]}]` (excluding the recipient).
   - Receiving devices validate and bound hints (LAN private/link-local non-loopback or Tailscale `100.64.0.0/10` only, max 8 own IPs, max 16 peers × 4 IPs, max 64 stored hints, 5 min TTL), probe hinted peers over mutual TLS `hello`, and never trust unverified gossip until TLS identity is confirmed.
   - Android persists last-seen Tailscale IPs for paired devices and friends (`peer-ips.json`, max 64 entries) and probes them directly so two phones rediscover each other over Tailscale without a Linux host online.
   - Android ≤ 13 mDNS resolution checks `info.hostAddresses` on API 33+ to avoid dropping peers when IPv6 resolves first.
2. **Always-online background service (Android):**
   - `AppSettings.receiveInBackground` defaults to `true`.
   - When `receiveInBackground` is enabled and `NearbyService` runs, `NearbyNeeds.browse` stays `true` regardless of whether an account is set, keeping friends and other devices visible/online after quitting the app.
   - `NearbyService.onTaskRemoved` leaves the service running while `receiveInBackground` is `true`, and `serviceRefused()` only disables `receiveInBackground` when the app is in the foreground.
3. **BLE default ON + "Scan nearby" button (Android):**
   - `AppSettings.bluetoothWithoutNetwork` defaults to `true`.
   - Devices tab exposes a visible "Scan nearby" button that triggers `NearbyHub.scanNow()` (mDNS restart, Tailscale/LAN mesh immediate re-probe, BLE brief scan) + `refreshAllStatuses()`, and prompts Bluetooth/radio permissions or enablement when missing/off.
4. **Walkie-Talkie notification Reply button (Android):**
   - Active Walkie-Talkie notification adds a `Reply` / `Stop` toggle action (`WALKIE_REPLY`) alongside `Leave` and `Turn off`, allowing speaking without leaving the current screen.
   - `NearbyService` declares `connectedDevice|microphone` FGS type and upgrades gracefully only when `RECORD_AUDIO` is granted (falling back to `connectedDevice` on error).
   - Leaving the app stops screen-held PTT via `walkie.screen(false)` without cutting off an active notification-initiated reply.
5. **Trackpad default (Web viewer):**
   - When `localStorage.getItem('ghostdesk.hideVirtualMouse')` is unset, `hideVirtualMouse` defaults to `true` (Trackpad mode, virtual mouse buttons hidden). Explicit `'0'` still shows Trackpad + buttons.
   - Control Center orders `Trackpad` first.
6. **Version & release:**
   - Bump version once to `2.5.0` (Android `versionCode = 19`), update docs and `site/`, pass all checks, push to `main`, watch auto-release `v2.5.0` until green/public, and sync `sabil` and `Pixel 5`.

## Non-goals

- Changing `POST /api/session/unlock` or any auth/security gate.
- Re-enabling Windows CI/release or Telegram crash bot.
- Breaking v2.4.0 wire compatibility (`ips` and `peers` on `hello` are optional).
- Sharing loopback (`127.0.0.0/8`) or public WAN IPv4 addresses via mesh gossip.

## Edge cases

- Older v2.4.0 peers omitting `ips`/`peers`: parse succeeds cleanly with empty lists.
- Malformed, oversized, duplicate, own, loopback, or public IPs in `hello`: silently skipped without failing parsing or triggering outbound probes.
- Hidden or `PAIRED`-only devices: preserve anonymous throwaway-key hello probing until peer TLS certificate proves trusted/friend.
- Android 14+ background microphone FGS restrictions: catch exceptions and fall back to `connectedDevice` without crashing or turning off `receiveInBackground`.
- App restart/task removal with `receiveInBackground = true`: service stays alive (`START_STICKY`).

## Affected layers

- `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts`
- `web/` (`control-center.js`, `app.js`, `mobile-ui.js`), `tests/control-center.test.mjs`
- `linux/src/nearby/` (`tr_nearby_wire.{h,c}`, new `tr_nearby_mesh.{h,c}`, `tr_nearby.h`, `tr_nearby_receive.c`, `tr_nearby_tailnet.c`, `tr_nearby_devices.c`), `linux/tests/`
- `android/app/src/main/AndroidManifest.xml`, `android/.../data/Models.kt`, `SettingsRepository.kt`, `android/.../nearby/` (new `NearbyMesh.kt`, wire/tailnet/ask/look/receive/tracker/discovery/hub/service/notifications), `android/.../walkie/`, `android/.../ui/hub/HubScreen.kt`, `AppNav.kt`, `android/app/src/test/`
- `site/`, `README.md`, `icm/docs/`

## Acceptance check

- Web JS tests (`node --experimental-default-type=module --test tests/*.test.mjs`) and `python3 tests/web_smoke.py` pass.
- Linux full + headless builds and `ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'` pass (including new mesh tests).
- Android `:app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8` pass.
- Desktop `types`, `test`, `build` pass.
- `links.py`, `check_caps.py`, and `check_icm.py --require-clean-specs` pass.
- GitHub Actions `CI`, `Release` (`v2.5.0`), and `Deploy GitHub Pages` green; `sabil` and `Pixel 5` updated.
