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
| Web layers | CSS load order `tokens.css` → `style.css` → `theme.css` → `surfaces.css` → `dock.css` → `controls.css` → `gamepad.css`; JS `api.js`/`i18n.js`/`quality.js`/`gamepad-model.js`/`gamepad-wire.js` → `codec.js`/`input*.js`/`transfer*.js` → `session-controls.js`/`panel-stream.js`/`gamepad-{view,edit,mapping}.js` → `control-center.js`/`gamepad.js`/`dock-menu.js` → `panels.js`/`overlay.js` → `session.js`/`app.js` |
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
| Host HTTP API | `GET /api/status`, `POST /api/offer`, `POST /api/sessions/<id>/stream`, `POST /api/session/mode`, `POST /api/session/unlock`, `POST /api/power/screen`, `GET/POST /api/clipboard`, `GET/POST /api/clipboard/image`, `POST /api/files/upload`, `GET /api/files/download`, `POST /api/update/check`, `POST /api/update/install`, `POST /api/update/settings`; local callers only: `GET /api/nearby`, `POST /api/nearby/{send,answer,cancel,visible,pair,pair-answer,unpair,who,passkey}` |
| Config directory | `~/.config/ghostdesk/` (portal restore tokens, local auth key, direct token, nearby key, paired devices and passkey verifier, preferences) |
| Status `gamepad` field | `{ "available": bool, "reason": "" \| "missing" \| "permission" }` (Linux hosts) |
| Gamepad data channel | `0x20` connect `[type 1=Xbox, 2=PlayStation]`, `0x21` state (17 bytes), `0x22` disconnect |
| Stream presets | `game_720p60` (1280×720@60, 7 Mbps), `game_720p30` (1280×720@30, 4 Mbps), `native`, `saver`. The two 720p presets hold their exact frame rate; the others treat it as a maximum. Offers and live stream updates both take the optional preset field, and an optional boolean `steady` that overrides it. |
| Viewer quality | `saver` (1280×720, up to 30 fps, 2.5 Mbps) or `<resolution>-<refresh>`: `360p`, `480p`, `720p`, `1080p`, `native` with `30`, `60`, `auto`. Mbps at 30/60: 1.5/2.5, 2.5/4, 4/7, 8/14, `native` none; `auto` above 60 fps gets 1.4× the 60 value. Sent as preset `saver` or `native`, with `steady` true for 30 and 60 |
| Nearby sharing | DNS-SD `_ghostdesk-share._tcp`, instance `GhostDesk <id>`, TXT `v`, `id`, `name`, `type`; TLS 1.2+ with a P-256 key on both sides; `id` = first 32 hex digits of the key's SHA-256, device code = first 16 as `XXXX-XXXX-XXXX-XXXX` |
| Nearby hello | After the TLS handshake, instead of an offer: `{"v":1,"type":"hello","name","device":"desktop"\|"phone","port"}`; a hidden asker leaves out `name`, `device` and `port`. Answer `{"type":"hello","name","device"}`, or `refuse` (`hidden`, `limit`; 1.7 says `invalid`), 10 s in all. Finds devices on Tailscale, which carries no mDNS; always asked on port `7445` |
| Nearby routes | `lan` first, for 2 s when a `tailnet` route remains, then `tailnet`; the `id` must match on each. `GET /api/nearby` gives `"via"`: `lan` or `tailscale` |
| Nearby pairing | First message `{"v":1,"type":"pair","name","device","method"}`. `compare`: `commit`, `nonce`, `reveal`, then a six-digit number from SHA-256 over both ids and nonces, and `confirm` from both sides. `passkey`: SRP-6a, 3072-bit group of RFC 5054, SHA-256, verifier from PBKDF2-HMAC-SHA256 (600000 rounds); `challenge`, `proof`, `paired`. 1.8 and older answer `invalid` |
| Nearby pairing limits | 10 s per step, 60 s for people; 64 paired devices; passkey 6 to 64 code points, no control characters or loose accents (U+0300–U+036F). Five wrong passkeys in 10 min over all devices pause pairing by passkey for 10 min; five requests by number that end without the asked owner deciding pause those likewise |
| Nearby `who` | `everyone`, `paired` or `nobody`, in `nearby.json` and Android's `settings.json`; damaged means `nobody` |
| Nearby limits | 256 files, 64 KiB of file list; answer 60 s; 1 KiB per 30 s; 64 MiB spare space; 8 connections (3 per address), 3 waiting requests (1 per device and address), 64 listed devices (8 per address); 3 refusals or timeouts in 10 min block the address for 10 min |
| Session modes | `open_physical`, `open_virtual_privacy`, `new_isolated` |

## Security and tenancy

| Item | Value |
|---|---|
| Auth mechanism | Tailscale peer identity OR Direct mode bearer/session token + loopback `X-Local-Key` for local CLI |
| Remote unlock | `POST /api/session/unlock` requires authenticated session + Origin check + rate limit (5 attempts / 60s) + PAM verify (`libpam.so.0` dlopen) + `explicit_bzero()` |
| Nearby peers | Only private or link-local addresses inside a subnet of an own Wi-Fi or Ethernet interface, plus loopback; and Tailscale: a peer inside `100.64.0.0/10` whose connection uses this device's own Tailscale address, any other use of that range being refused. They can only ask who this is, ask to pair and ask to send files; with `paired`, strangers get none of these. Files of paired devices start without asking. Pairing never gives a token, screen, input or `/api` access |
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
| Ports and hostnames | Local HTTP `7442`, Tailscale Serve HTTPS `7443`, Direct mode `0.0.0.0:7442`; nearby sharing TCP `7445` (another free port when taken) and mDNS UDP `5353`, both to be allowed in a firewall |
| Default branch | `main` |
| Version source | `VERSION` file at repo root; same value in `linux/CMakeLists.txt` and `android/app/build.gradle.kts` (`versionName`, plus a higher `versionCode`) |
| Host sync rule | Once a release/change is verified, always update this local host machine (`ghostdesk update` + restart daemon + icon sync, or `.deb` install) and confirm `ghostdesk status` shows the new version |
| Push policy | Local commits only unless owner explicitly asks to push |
| CI / Releases | `.github/workflows/ci.yml`, `.github/workflows/release.yml`, `.github/workflows/pages.yml` (publishes `.deb`, `install.sh`, Android `.apk`, Windows `.zip`, `SHA256SUMS.txt` on `v*` tag; deploys `site/` to GitHub Pages) |
| Release watch | `gh run list --repo faycalrafa/ghostdesk -L 5` & `gh run watch <id> --repo faycalrafa/ghostdesk --exit-status` (on failure: `gh run view <id> --log-failed`, fix, re-verify, push again) |
| Crash / error alert bot | **Skipped by owner request** (do not wire Telegram bot) |
