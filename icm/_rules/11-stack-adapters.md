# Stack adapters — GhostDesk

Canonical source for every project-specific fact.

## Scope

- **Lives only here:** exact language/runtime/framework versions, stack CLI commands, ports,
  hostnames, packaging targets, and UI tokens.
- **Workspace tools are not stack facts:** `python3 -I icm/_tools/links.py`,
  `python3 -I icm/_tools/check_caps.py`, and `python3 -I icm/_tools/check_icm.py`.

## Identity

| Item | Value |
|---|---|
| Project | `GhostDesk` (`ghostdesk`) |
| Purpose | Lightweight native P2P remote desktop host (Linux primary, Windows secondary) with Linear/Obsidian Dark UI, screen-off virtual sessions, 720p30/60 game streaming, and `.deb` packaging. |
| Artifact that leaves the workspace | `ghostdesk_<ver>_<arch>.deb`, `ghostdesk-headless_<ver>_<arch>.deb`, Android APK (`com.ghostdesk.android`), Windows `x64` installer & portable `.zip` |
| Owner | `Faycal Rafa <rafafaycal@gmail.com>` |
| Repository | `https://github.com/faycalrafa/ghostdesk` |
| License | `AGPL-3.0-only` |

## Source roots and layers

| Item | Value |
|---|---|
| Source roots | `tailrtc/`, `shared/`, `linux/`, `windows/`, `web/`, `android/`, `scripts/`, `site/`, `tests/` |
| Languages / runtimes | C11 (GCC 13+ / Clang), C++20 (Windows MSVC 2022), Kotlin 2.3.20 / Compose (Android, JDK 17), ES Modules JS (Node 20+), CSS, HTML, Bash, Python 3.12+ |
| Build systems | CMake 3.20+ + Ninja (Linux), CMake 3.24+ + MSVC (Windows), Gradle 9.1.0 + AGP 9.0.1 (Android), zero-bundler vanilla ESM (Web) |
| Linux layers | `tailrtc`/`shared` → `util`/`settings`/`json` → `capture`/`encoder`/`input`/`session`/`wol`/`mdns` → `host`/`tailhttp` → `panel` (optional) / `main.c` |
| Web layers | CSS load order `tokens.css` → `style.css` → `theme.css` → `surfaces.css` → `ghost.css` → `dock.css` → `controls.css` → `gamepad.css`; JS `api.js`/`i18n.js`/`quality.js`/`gamepad-model.js`/`gamepad-wire.js`/`ghost.js` → `codec.js`/`input*.js`/`transfer*.js` → `session-controls.js`/`panel-stream.js`/`gamepad-{view,edit,mapping}.js` → `control-center.js`/`gamepad.js`/`dock-menu.js` → `panels.js`/`overlay.js` → `session.js`/`app.js`; local hub page `hub/index.html`: CSS `tokens.css` → `hub/hub.css` → `ghost.css`, JS `hub/hub-model.js`/`hub/hub-api.js` → `hub/hub.js` |
| Forbidden dependencies | `ghostdesk-cli` (`-DGHOSTDESK_ENABLE_HUB_UI=OFF`) must NOT link Cairo, Pango, GTK, Qt, or `src/panel/*.c`; no Apple/macOS code or legacy external update URLs |

## Commands

| Check | Exact command |
|---|---|
| Test (Web JS) | `node --experimental-default-type=module --test tests/*.test.mjs` |
| Smoke (Web) | `python3 tests/web_smoke.py` |
| Test (Linux C) | `ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'` |
| Test (Linux mDNS, isolated) | `unshare -rn sh -c 'ip link set lo up; ip link set lo multicast on; ip route add 224.0.0.0/4 dev lo; ctest --test-dir linux/build-full -R "^test_mdns$" --output-on-failure'` |
| Build (Linux Full) | `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full` |
| Build (Linux Headless CLI) | `cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless` |
| Package (`.deb` Full + Headless) | `./scripts/build-local-deb.sh` |
| Build (Windows x64) | `pwsh windows/build.ps1 -Architecture x64` |
| Test (Windows, after a `-Tests -Cache windows` build) | `ctest --test-dir windows/build-x64 -C Release --output-on-failure` |
| Test (TailRTC) | `cmake -S tailrtc -B tailrtc/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DTAILRTC_CRYPTO_BACKEND=openssl && cmake --build tailrtc/build && ctest --test-dir tailrtc/build --output-on-failure -j9` |
| Lint & shrink (Android, as CI) | `cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8` |
| Build & test (Android) | `cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug` |
| Link / doc check | `python3 -I icm/_tools/links.py` |
| Size caps | `python3 -I icm/_tools/check_caps.py` |
| ICM integrity check | `python3 -I icm/_tools/check_icm.py --require-clean-specs` |
| Live health check | `curl -fsS http://127.0.0.1:7442/api/status` |

## Limits

| Item | Value |
|---|---|
| File extensions covered by size cap | `.c`, `.h`, `.cpp`, `.hpp`, `.js`, `.mjs`, `.css`, `.html`, `.py`, `.sh`, `.yml`, `.yaml`, `.json`, `.toml` |
| Max source lines | `500` (ported upstream files >500 lines carry explicit `cap-exception:` headers) |
| Extra folders `check_caps.py` skips | `build-full`, `build-headless`, `assets` (plus default skips) |
| Generated files (never hand-edit) | Wayland protocol headers/sources in `build*/`, `dist/*.deb`, minified web copies in staging |
| Design aesthetic | Linear / Obsidian Dark: canvas `#111113`, chrome `#171719`, surface `#1B1B1E`/`#1E1E21`, active `#262629`, borders `rgba(255,255,255,0.08)`/`0.06`, text `#E4E4E7`/`#8E8E93`, CTA `#F4F4F5` on `#111113`, monospace chips `#8FB2F2` on `rgba(255,255,255,0.07)`, status `#4ADE80`/`#5CB874` & `#F87171`/`#E06C75`; no neon gradients or glowing shadows |

## Data and contracts

| Item | Value |
|---|---|
| Host HTTP API | `GET /api/status`, `POST /api/offer`, `POST /api/sessions/<id>/stream`, `POST /api/session/mode`, `POST /api/session/unlock`, `POST /api/power/screen`, `GET/POST /api/clipboard`, `GET/POST /api/clipboard/image`, `POST /api/files/upload`, `GET /api/files/download`, `POST /api/update/check`, `POST /api/update/install`, `POST /api/update/settings`; local callers only: `POST /api/portal/authorize`, `GET /api/nearby`, `POST /api/nearby/{account,pair,unpair,connect,access-answer,access-cancel,send,answer,cancel,visible,who}` |
| Status fields | signed-in `GET /api/status`: `nearbyId` (own nearby id, or empty); `networkPath` there and in `/stats`: `lan`, `direct` or `relay:<region>` |
| Local hub API | this computer only, never the direct listener or through a proxy: `POST /api/hub/ticket` (local key), `GET /hub/enter/<ticket>` (303 and cookie `gd_hub`), `GET /api/hub/state?since=V`, `POST /api/hub/{prompt,friend,<service>/<action>}` (local key or cookie, same `Origin`) |
| Service names | full build: user unit `app-ghostdesk.service` (the desktop portal reads the application `ghostdesk` from it; `ghostdesk-host.service` is its old name, a link in the `.deb`); headless: `ghostdesk-headless.service` |
| Config directory | `~/.config/ghostdesk/` (portal restore tokens, local auth key, direct token, nearby key, account verifier and secret, paired and removed devices, preferences) |
| Status `gamepad` field | `{ "available": bool, "reason": "" \| "missing" \| "permission" }` (Linux hosts) |
| Gamepad data channel | `0x20` connect `[type 1=Xbox, 2=PlayStation]`, `0x21` state (17 bytes), `0x22` disconnect |
| Stream presets | `game_720p60` (1280×720@60, 7 Mbps), `game_720p30` (1280×720@30, 4 Mbps), `native`, `saver`. The two 720p presets hold their exact frame rate; the others treat it as a maximum. Offers and live stream updates both take the optional preset field, and an optional boolean `steady` that overrides it. |
| Viewer quality | `saver` (1280×720, up to 30 fps, 2.5 Mbps) or `<resolution>-<refresh>`: `360p`, `480p`, `720p`, `1080p`, `native` with `30`, `60`, `auto`. Mbps at 30/60: 1.5/2.5, 2.5/4, 4/7, 8/14, `native` none; `auto` above 60 fps gets 1.4× the 60 value. Sent as preset `saver` or `native`, with `steady` true for 30 and 60 |
| Nearby sharing | DNS-SD `_ghostdesk-share._tcp`, instance `GhostDesk <id>`, TXT `v`, `id`, `name`, `type`, `user` (only with an account and `who` = `everyone`); TLS 1.2+ with a P-256 key on both sides; `id` = first 32 hex digits of the key's SHA-256, device code = first 16 as `XXXX-XXXX-XXXX-XXXX` |
| Nearby hello | After the TLS handshake, instead of an offer: `{"v":1,"type":"hello","name","device":"desktop"\|"phone","port","user"}`; a hidden asker leaves out all but `v` and `type`. Answer `{"type":"hello","name","device","user"}`, or `refuse` (`hidden`, `limit`; 1.7 says `invalid`), 10 s in all. Finds devices on Tailscale, which carries no mDNS; always asked on port `7445` |
| Nearby routes | `lan` first, for 2 s when a `tailnet` route remains, then `tailnet`; the `id` must match on each. `GET /api/nearby` gives `"via"`: `lan` or `tailscale` |
| Nearby account | Username 2 to 32 code points and at most 63 bytes, spaces trimmed, no control characters or U+0300–U+036F; compared with ASCII letters lowered. Passkey 8 to 64 code points, easy ones refused. Secret = hex PBKDF2-HMAC-SHA256(NFC passkey, `ghostdesk-account\|<folded username>`, 600000 rounds, 32 bytes). `user` is optional in mDNS, `hello`, `offer`, `pair` and `connect`; an invalid one counts as absent |
| Nearby pairing | `{"v":1,"type":"pair","method":"account","name","device","user","a"}`, then `challenge`, `proof`, `paired`: SRP-6a, 3072-bit group of RFC 5054, SHA-256, with the secret as passkey and a random 16-byte salt for the verifier. Refusals `nopasskey`, `passkey`, `limit`, `busy`, `hidden` (also a removed device). The 1.9 methods `compare` and `passkey` get `hidden`; `invalid` means `version`. `{"v":1,"type":"unpair"}` drops the sender, answer `done` |
| Nearby automatic pairing | Listed, unpaired, not removed devices with the same username, one at a time; checked on changes and every 5 s. The smaller id asks at once, the other after 15 s. `busy`: after 5 s; `unreachable`, `hidden`, or `connection`/`timeout` before the proof: 60 s doubling to 15 min; otherwise not again until the account changes or a restart |
| Nearby connect | `{"v":1,"type":"connect","name","device","user"}`. A computer answers `{"type":"access","port","token","url"}` or `refuse` (`declined`, `timeout`, `busy`, `limit`, `hidden`, `unavailable`, `invalid`). Locally `port` and 64-hex `token`, `url` only with Tailscale Serve; over Tailscale only `url` (`https://<labels>.ts.net[:port]`). Opened as `http://<address>:<port>/t/<token>`. Paired: at once; others: after `Allow`, 60 s. Phones refuse |
| Nearby services | A first message of type `service` opens a channel on the same connection; messages, packets, refusals and per-service payloads are in [`nearby-services.md`](../docs/nearby-services.md) |
| Access grants | Memory only, bound to device id and IPv4 address, compared in constant time. Paired: end 24 h after last use; others: 120 s idle without an open session, 12 h in all; at most 64. Ended by removal, account change, shutdown. While the direct port is open only for grants, the QR token is refused |
| Nearby pairing limits | 10 s per step, 60 s for people; 64 paired and 64 removed devices. Five wrong passkeys in 10 min over all devices pause pairing for 10 min, doubled within a day up to 24 h |
| Nearby files | `who` (`everyone`, `paired`, `nobody`; damaged means `nobody`) and `setupDone` in `nearby.json`, Android in `settings.json`; `nearby-account.json` and `nearby-devices.json`, Android `account.json` and `devices.json` in `noBackupFilesDir/nearby`; 0600, atomic. The 1.9 files are never read and are deleted once an account is saved |
| Nearby limits | 256 files, 64 KiB of file list; answer 60 s; 1 KiB per 30 s; 64 MiB spare space; 8 connections (3 per address), 3 waiting requests (1 per device and address), 64 listed devices (8 per address); 3 refusals or timeouts in 10 min block the address for 10 min |
| Android Bluetooth HID | "GhostDesk Remote", `SUBCLASS1_COMBO`, US keyboard layout. Report ids: 1 keyboard (8 bytes), 2 mouse (7), 3 consumer control (2), 4 gamepad (13) |
| Session modes | `open_physical`, `open_virtual_privacy`, `new_isolated` |

## Security and tenancy

| Item | Value |
|---|---|
| Auth mechanism | Tailscale peer identity OR Direct mode bearer/session token or access grant + loopback `X-Local-Key` for local CLI |
| Remote unlock | `POST /api/session/unlock` requires authenticated session + Origin check + rate limit (5 attempts / 60s) + PAM verify (`libpam.so.0` dlopen) + `explicit_bzero()` |
| Nearby peers | Only private or link-local addresses inside a subnet of an own Wi-Fi or Ethernet interface, plus loopback; and Tailscale: a peer inside `100.64.0.0/10` whose connection uses this device's own Tailscale address, any other use of that range being refused. They can only ask who this is, ask to pair, ask to send files and ask to control; with `paired`, strangers get none of these. Files of paired devices start without asking, and paired devices get an access grant without asking; strangers get one only after `Allow` |
| Public routes | Static `web/` viewer assets, `GET /api/status` (redacted when unauthenticated in direct mode) |
| Irreversible actions | Release tagging/publishing, terminating isolated desktop sessions, package install |

## Experience

| Item | Value |
|---|---|
| Locales | `en` (default) + ported `web/i18n/*.json` (`fr`, `es`, `de`, `ja`, `ko`, `pt`, `zh-Hans`, `zh-Hant`) |
| Direction | `LTR` |
| Accessibility baseline | Keyboard navigation, ARIA labels/roles, `focus-visible` outlines, high-contrast `#E4E4E7` on `#111113` |

## Delivery

| Item | Value |
|---|---|
| Deployment target | Ubuntu 24.04+ / KDE neon `.deb` (`amd64`, `arm64`, full + headless CLI); Windows 10/11 `x64` |
| Ports and hostnames | Local HTTP `7442`, Tailscale Serve HTTPS `7443`, Direct mode `0.0.0.0:7442`; nearby sharing TCP `7445` (another free port when taken) and mDNS UDP `5353`, both to be allowed in a firewall; while casting a temporary HTTP server on a free TCP port, to be allowed in a firewall for the local network only |
| Default branch | `main` |
| Version source | `VERSION` file at repo root; same value in `linux/CMakeLists.txt` and `android/app/build.gradle.kts` (`versionName`, plus a higher `versionCode`) |
| Host sync rule | Once a release/change is verified, always update this local host machine (`ghostdesk update` + restart daemon + icon sync, or `.deb` install) and confirm `ghostdesk status` shows the new version |
| Push policy | Local commits only unless owner explicitly asks to push |
| CI / Releases | `.github/workflows/ci.yml`, `.github/workflows/release.yml`, `.github/workflows/pages.yml` (publishes `.deb`, `install.sh`, Android `.apk`, Windows `.zip`, `SHA256SUMS.txt` on `v*` tag; deploys `site/` to GitHub Pages) |
| Release watch | `gh run list --repo faycalrafa/ghostdesk -L 5` & `gh run watch <id> --repo faycalrafa/ghostdesk --exit-status` (on failure: `gh run view <id> --log-failed`, fix, re-verify, push again) |
| Crash / error alert bot | **Skipped by owner request** (do not wire Telegram bot) |
