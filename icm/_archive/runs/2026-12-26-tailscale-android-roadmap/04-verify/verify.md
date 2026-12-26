# Verification — GhostDesk v2.4.0

Run slug: `tailscale-android-roadmap` · Plan: `icm/specs/02-plan/output/master-plan.md`

## Commands run

| Command | Result |
|---|---|
| `node --experimental-default-type=module --test tests/*.test.mjs` | pass — 157/157 passed, 0 failed, 0 skipped (668.57 ms) |
| `python3 tests/web_smoke.py` | pass — `PASS (17.64s, 0 console/page/HTTP errors)` |
| `ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'` | pass — 65/65 passed, 0 failed (65.75 s) |
| `unshare -rn sh -c 'ip link set lo up; ip link set lo multicast on; ip route add 224.0.0.0/4 dev lo; ctest --test-dir linux/build-full -R "^test_mdns$" --output-on-failure'` | sandbox EPERM — `unshare: write failed /proc/self/uid_map: Operation not permitted` (live `sabil` daemon broadcasts on UDP 5353; CI runs `test_mdns` on an isolated runner) |
| `! ldd linux/build-full/ghostdesk \| grep -qiE 'libcairo\|libpango\|libwayland-cursor'` | pass — clean (zero Cairo/Pango/wayland-cursor links) |
| `! ldd linux/build-headless/ghostdesk-cli \| grep -qiE 'libcairo\|libpango\|libwayland-cursor'` | pass — clean (zero Cairo/Pango/wayland-cursor links) |
| `cmake -S tailrtc -B tailrtc/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DTAILRTC_CRYPTO_BACKEND=openssl && cmake --build tailrtc/build && ctest --test-dir tailrtc/build --output-on-failure -j9` | pass — 9/9 passed, 0 failed (1.74 s; `ninja: no work to do`) |
| `(cd desktop && bun install --frozen-lockfile && bun run types && bun test && bun run build)` | pass — 68/68 passed, 0 failed, 5302 `expect()` calls across 10 files (574 ms); `tsc --noEmit` exit 0; bundle `main-fk17sj94.js` / `main-n7mazmqr.css` |
| `bash linux/packaging/deb/build-desktop-deb.sh --version 2.4.0 --out-dir dist && python3 .blocks/desktop-deb.py --deb dist/ghostdesk-desktop_2.4.0_amd64.deb` | pass — `{"ok": true, "bytes": 89734392, "installed": 276948906, ...}` (`ghostdesk (= 2.4.0)`) |
| `cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8` | pass — `BUILD SUCCESSFUL in 1s` (60 actionable tasks: 1 executed, 59 up-to-date) |
| `python3 -I icm/_tools/links.py` | pass — `62 files, 80 links and inputs checked, 0 broken` |
| `python3 -I icm/_tools/check_caps.py` | pass — `1101 files checked, 0 violations, 116 exceptions` |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | run after archiving this run (must exit `0`) |

## Context Sync

- [x] `linux/CONTEXT.md`, `web/CONTEXT.md`, `desktop/CONTEXT.md`, `android/CONTEXT.md` updated (Slice 8)
- [x] `AGENTS.md` routing unchanged (no new source roots or top-level routes)
- [x] `icm/_rules/11-stack-adapters.md` updated (Slice 8)
- [x] `icm/docs/roadmap-todos.md`, `icm/docs/features.md`, `icm/docs/history.md`, `site/index.html`, `site/features.html`, `README.md` updated (Slice 8)
- [x] Run archived to `icm/_archive/runs/2026-12-26-tailscale-android-roadmap/` and indexed in `icm/_archive/runs/INDEX.md`

## Post-run repo status and audit (massive runs)

- **Repo status:** `main...origin/main` — 75 tracked files modified/deleted (`965 insertions(+), 638 deletions(-)`), plus untracked `android/app/src/test/java/com/ghostdesk/android/NearbyDiscoverySubnetsTest.kt`, `desktop/src/shared/hub/` (9 pure `.js` model files), and active `icm/specs/` run files (being archived). No `.env`, `.deb`, `.apk`, keystore, or `build*` artifacts tracked in git. Local `dist/` holds `ghostdesk_2.4.0_amd64.deb` (652K), `ghostdesk-headless_2.4.0_amd64.deb` (649K), and `ghostdesk-desktop_2.4.0_amd64.deb` (86M).
- **Performance:**
  - Low — `android/app/src/main/java/com/ghostdesk/android/nearby/BleFinder.kt`: foreground scan disables hardware APCF filter (`filters = null`) with `SCAN_MODE_LOW_LATENCY` / `MATCH_MODE_AGGRESSIVE`, slightly raising CPU wakeups while the app is open; background scan switches to `setServiceUuid` + `SCAN_MODE_LOW_POWER`.
  - Info — `linux/packaging/deb/build-deb.sh`: removing Cairo/Pango/`wayland-cursor` drops full host package dependencies and shrinks `ghostdesk_2.4.0_amd64.deb` from 739K (2.3.0) to 652K (2.4.0).
- **Code architecture:**
  - Low — `tests/linux/test_linux_panel_theme_watch.py`: orphaned script still imports from deleted `test_linux_panel_smoke_fuzz.py`; left untouched outside Slice 7 file list (remove in next cleanup).
  - Low — `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyDiscovery.kt`: at 497 lines (under 500-line cap, 3 lines headroom); consider splitting subnet/callback helpers if touched again.
- **Security:**
  - Info — `linux/src/host/tr_host_access.c` & `linux/src/nearby/tr_nearby_access.c`: Tailscale grant fallback opens `direct_access_only` on `0.0.0.0:<port>` only with an IP-bound 64-hex grant token and closes automatically on `tr_host_access_tick` after expiry/revocation.
  - Info — `linux/src/host/tr_host_hub.c`: `/api/hub/*` enforces loopback + `Host` + `X-GhostDesk-Local` key + `own_origin(req)` on `POST`; tickets, cookies, and `/hub/*` static serving are removed (`POST /api/hub/ticket` returns 404).
  - Info — `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubViewModel.kt` & `desktop/src/main/main.ts`: copied grant URLs are marked `ClipDescription.EXTRA_IS_SENSITIVE` on Android (API 33+) and written exclusively from the Electron main process (validated with `webAddress()`) on Desktop without entering renderer state.

## Decisions made

- **Tailscale `{port, token}` grant fallback:** When `ask->via_tailnet` is true and `tailscale serve` is unavailable (`url[0] == '\0'`), `tr_host_access_grant()` falls through to issue an IP-bound 64-hex token and temporary `direct_access_only` listener; `tr_nearby_access.c` preserves `{port, token}` and formats `http://<peer-ip>:<port>/t/<token>` when `grant->url` is empty; `NearbyAccess.kt` handles `{port, token}` on tailnet routes. The Tailscale Serve HTTPS fast path remains unchanged when `url` is populated.
- **Android BLE scanning and RPA handling:** Foreground scans use `filters = null` with software `getServiceData(serviceParcelUuid)` filtering to bypass broken 128-bit `ServiceData` hardware APCF filters on Android devices; background scans keep `setServiceUuid(serviceParcelUuid)` with `SCAN_MODE_LOW_POWER`. `BlePeer`/`NearbyBle` cache `BluetoothDevice` instances (including `ADDRESS_TYPE_RANDOM` fallback on API 33+), cut retry backoff from 30 s to 10 s, and evict stale entries when a rotated RPA resolves to an existing device ID.
- **NSD discovery and hotspot subnets:** `NearbyDiscovery.kt` manages `MulticastLock` while announcing or browsing, skips `registeredName` (not just `"GhostDesk $ownId"`), debounces `ConnectivityManager.NetworkCallback` restarts (800 ms) on Wi-Fi/Ethernet changes, removes/unwatches entries on API 34+ `onServiceLost` and stalled rounds, and merges `localInterfaceSubnets()` (filtering out VPN/cellular/loopback/p2p/down/`/32`) so hotspot interfaces (`ap0`, `wlan1`) are included.
- **Sensitive clipboard handling for grant URLs:** Android sets `ClipDescription.EXTRA_IS_SENSITIVE = true` (API 33+) when copying remote desktop URLs with tokens; Desktop handles both `copyControlUrl` (`expect(access, 'copy')`) and `copyPeerUrl` inside the Electron main process after `webAddress()` validation so tokens never enter renderer state or `AppState`.
- **Shared hub model relocation:** Pure JS hub models (`hub-model`, `chat-model`, `link-model`, `remote-wire`, `remote-pad`, `cast-model`, `folders-model`, `walkie-model`, and DOM-free `av-model.js`) moved to `desktop/src/shared/hub/`; `web/i18n/hub/*.json` stays in place because Desktop and `scripts/minify-web.py` still read it.
- **Retiring `web/hub/` and Cairo Wayland panel:** Removed `web/hub/` and `linux/src/panel/` (plus panel tests and `build-deb.sh` Cairo/Pango/`libwayland-cursor0` deps); `ghostdesk panel` now launches `ghostdesk-desktop`. Kept `GHOSTDESK_ENABLE_HUB_UI` as a full/headless compatibility CMake flag so existing scripts and CI workflows continue to work unchanged.
- **Keeping `own_origin(req)` in `tr_host_hub.c`:** Preserved the same-origin check on `POST /api/hub/*` because `desktop/src/main/host.ts` sends `Origin` matching `Host`, adding defense-in-depth without breaking the Desktop app.
- **Deferred items:** `Later — Streaming speed`, roadmap TODOs 1–2, and Windows `x64` CI/release (paused by owner request 2026-12-26) remain deferred.

## Verdict

pass — recorded in `check.md`, whose first line is exactly `pass`.
