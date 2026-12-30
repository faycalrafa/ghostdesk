# Stack adapters — Lightsout

Canonical source for every project-specific fact.

## Scope

- **Lives only here:** exact language/runtime/framework versions, stack CLI commands, ports,
  hostnames, packaging targets, and UI tokens.
- **Workspace tools are not stack facts:** `python3 -I icm/_tools/links.py`,
  `python3 -I icm/_tools/check_caps.py`, and `python3 -I icm/_tools/check_icm.py`.

## Identity

| Item | Value |
|---|---|
| Project | `Lightsout` (technical name `ghostdesk`) |
| Purpose | Lightweight native P2P remote desktop host (Linux primary, Windows secondary) with Linear/Obsidian Dark UI, screen-off virtual sessions, 720p30/60 game streaming, and `.deb` packaging. |
| Artifact that leaves the workspace | `ghostdesk_<ver>_<arch>.deb`, `ghostdesk-headless_<ver>_<arch>.deb`, `ghostdesk-desktop_<ver>_<arch>.deb`, Android APK (`com.ghostdesk.android`), Windows `x64` installer & portable `.zip` |
| Owner | `Faycal Rafa <rafafaycal@gmail.com>` |
| Repository | `https://github.com/faycalrafa/ghostdesk` |
| License | `AGPL-3.0-only`; a modified version of TailRemote by Lewis Orton (AGPL-3.0). Never remove its credit from `README.md`, `THIRD_PARTY_LICENSES.md`, `tailrtc/README.md` or the site footers |

## Old name in technical words

The product is Lightsout. These stay as they were, so that installed copies update and keep their data.

| Kept | Examples |
|---|---|
| Android id and style names | `com.ghostdesk.android` |
| Package, binary and service names | `ghostdesk`, `ghostdesk-headless`, `ghostdesk-desktop`, `app-ghostdesk.service` (`lightsout` is a link beside `ghostdesk`, full package only) |
| Files and folders | `~/.config/ghostdesk`, `~/.config/GhostDesk` (desktop app profile), `Pictures/GhostDesk`, `Send to GhostDesk` script folder, release file names |
| Protocol and device words | `_ghostdesk-share._tcp`, `X-GhostDesk-Local`, `window.GhostDeskAndroid`, `GhostDesk Remote`, `GHOSTDESK_*`, certificate `CN` |
| Code and repository | identifiers, comments, `faycalrafa/ghostdesk` |

## Source roots and layers

| Item | Value |
|---|---|
| Source roots | `tailrtc/`, `shared/`, `linux/`, `windows/`, `web/`, `android/`, `desktop/`, `relay/`, `scripts/`, `site/`, `tests/` |
| Languages / runtimes | C11 (GCC 13+ / Clang), C++20 (Windows MSVC 2022), Kotlin 2.3.20 / Compose (Android, JDK 17), ES Modules JS (Node 20+), CSS, HTML, Bash, Python 3.12+; desktop app: TypeScript 7.1.2, React 19.3.1, Electron 45.8.2, Bun 1.5.0; relay: Rust 1.86 (static musl, `FROM scratch`) |
| Build systems | CMake 3.20+ + Ninja (Linux), CMake 3.24+ + MSVC (Windows), Gradle 9.1.0 + AGP 9.0.1 (Android), zero-bundler vanilla ESM (Web), `Bun.build` (`desktop/build.ts`), Cargo + Docker (`relay/Dockerfile`) |
| Native library `lo_reach` | `shared/CMakeLists.txt` (Linux static library; Android `liblo.so`); NDK `28.2.13676358` and SDK CMake `3.31.6` (`sdkmanager "ndk;28.2.13676358" "cmake;3.31.6"`); Monocypher 4.0.3, KCP 2.1.1, libsecp256k1 0.8.0 in `shared/third_party/` |
| Linux layers | `tailrtc`/`shared` → `util`/`settings`/`json` → `capture`/`encoder`/`input`/`session`/`wol`/`mdns` → `nearby` → `net` → `host`/`tailhttp` → `services` / `main.c` |
| Web layers | CSS load order `tokens.css` → `style.css` → `theme.css` → `surfaces.css` → `ghost.css` → `dock.css` → `controls.css` → `gamepad.css`; JS `api.js`/`i18n.js`/`quality.js`/`gamepad-model.js`/`gamepad-wire.js`/`ghost.js` → `codec.js`/`input*.js`/`transfer*.js` → `session-controls.js`/`panel-stream.js`/`gamepad-{view,edit,mapping}.js` → `control-center.js`/`gamepad.js`/`dock-menu.js` → `panels.js`/`overlay.js` → `session.js`/`app.js` (`web/hub/` retired; `web/i18n/hub/*.json` stays for Desktop) |
| Desktop layers | `src/shared` (including pure hub models in `src/shared/hub/`) → `src/main` (`calls` → `host` → `state` → `main`) and `src/ui`; `ui/` imports only `shared/` and modules of `web/`, `main/` never `ui/`; only `main/host.ts` reads the local key |
| Forbidden dependencies | Neither `ghostdesk` nor `ghostdesk-cli` may link Cairo, Pango, GTK, Qt, or `wayland-cursor` (Cairo panel retired); no `src/panel/*.c`, no `web/hub/`, no Apple/macOS code or legacy external update URLs |

## Commands

| Check | Exact command |
|---|---|
| Test (Web JS) | `node --experimental-default-type=module --test tests/*.test.mjs` |
| Smoke (Web) | `python3 tests/web_smoke.py` |
| Test (Linux C) | `ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'` |
| Test (Linux mDNS, isolated) | `unshare -rn sh -c 'ip link set lo up; ip link set lo multicast on; ip route add 224.0.0.0/4 dev lo; ctest --test-dir linux/build-full -R "^test_mdns$" --output-on-failure'` |
| Build (Linux Full) | `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full` |
| Build (Linux Headless CLI) | `cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless` |
| Test (Linux, networks of namespaces; never package this build) | `cmake -S linux -B linux/build-hooks -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF -DGHOSTDESK_TEST_HOOKS=ON && cmake --build linux/build-hooks && python3 .blocks/reach-e2e.py --bin linux/build-hooks/ghostdesk-cli && python3 .blocks/net-e2e.py --bin linux/build-hooks/ghostdesk-cli && python3 .blocks/fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli && python3 .blocks/relay-e2e.py --bin linux/build-hooks/ghostdesk-cli --relay dist/relay/lightsout-relay && python3 .blocks/link-e2e.py --bin linux/build-hooks/ghostdesk-cli --relay dist/relay/lightsout-relay && python3 .blocks/server-e2e.py --bin linux/build-hooks/ghostdesk-cli --relay dist/relay/lightsout-relay` (the stories with 3.4.0 also need `--old-bin` and `--old-relay`, see `ci.yml`) |
| Package (`.deb` Full + Headless) | `./scripts/build-local-deb.sh` |
| Package (desktop app, after its build and runtime) | `bash linux/packaging/deb/build-desktop-deb.sh --version <ver> --out-dir dist && python3 .blocks/desktop-deb.py --deb dist/ghostdesk-desktop_<ver>_<arch>.deb` |
| Build (Windows x64, paused) | `pwsh windows/build.ps1 -Architecture x64` (CI/release paused by owner request 2026-12-26) |
| Test (Windows, after a `-Tests -Cache windows` build) | `ctest --test-dir windows/build-x64 -C Release --output-on-failure` |
| Test (TailRTC) | `cmake -S tailrtc -B tailrtc/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DTAILRTC_CRYPTO_BACKEND=openssl && cmake --build tailrtc/build && ctest --test-dir tailrtc/build --output-on-failure -j9` |
| Lint & shrink (Android, as CI) | `cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8` |
| Build & test (Android) | `cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug` |
| Test & build (desktop app) | `(cd desktop && bun install --frozen-lockfile && bun run types && bun test && bun run build)`; Electron's runtime once: `bun desktop/node_modules/electron/install.js` |
| Test & build (relay micro-server) | `docker build --target test -f relay/Dockerfile relay && docker build -t fayalrafa/lightsout-relay:latest -f relay/Dockerfile relay`; the deployment guide: `bash relay/tests/guide.sh` |
| Link / doc check | `python3 -I icm/_tools/links.py` |
| Size caps | `python3 -I icm/_tools/check_caps.py` |
| ICM integrity check | `python3 -I icm/_tools/check_icm.py --require-clean-specs` |
| UI literals | `python3 -I icm/_tools/check_ui.py --base main --tokens web/tokens.css 'android/app/src/main/java/com/ghostdesk/android/theme/*.kt' 'android/app/src/main/java/com/ghostdesk/android/ui/ghost/*.kt' web/ghost.js web/ghost.css site/index.html` (the last one holds the logo) |
| Live health check | `curl -fsS http://127.0.0.1:7442/api/status` |

## Limits

| Item | Value |
|---|---|
| File extensions covered by size cap | `.c`, `.h`, `.cpp`, `.hpp`, `.js`, `.mjs`, `.css`, `.html`, `.py`, `.sh`, `.yml`, `.yaml`, `.json`, `.toml` |
| Max source lines | `500` (ported upstream files >500 lines carry explicit `cap-exception:` headers) |
| Extra folders `check_caps.py` skips | `build-full`, `build-headless`, `build-hooks`, `assets`, `target` (plus default skips) |
| Generated files (never hand-edit) | Wayland protocol headers/sources in `build*/`, `dist/*.deb`, minified web copies in staging |
| Design aesthetic | Linear / Obsidian Dark: canvas `#111113`, chrome `#171719`, surface `#1B1B1E`/`#1E1E21`, active `#262629`, borders `rgba(255,255,255,0.08)`/`0.06`, text `#E4E4E7`/`#8E8E93`, CTA `#F4F4F5` on `#111113`, monospace chips `#8FB2F2` on `rgba(255,255,255,0.07)`, status `#4ADE80`/`#5CB874` & `#F87171`/`#E06C75`; no neon gradients or glowing shadows |

## Data and contracts

| Item | Value |
|---|---|
| Host HTTP API | `GET /api/status`, `GET /api/peers`, `POST /api/offer`, `POST /api/sessions/<id>/stream`, `POST /api/session/mode`, `POST /api/session/unlock`, `POST /api/power/screen`, `GET/POST /api/clipboard`, `GET/POST /api/clipboard/image`, `POST /api/files/upload`, `GET /api/files/download`, `POST /api/update/check`, `POST /api/update/install`, `POST /api/update/settings`; local callers only: `POST /api/portal/authorize`, `GET /api/nearby`, `POST /api/nearby/{scan,account,pair,unpair,connect,access-answer,access-cancel,send,answer,cancel,visible,who,qr,qr-hide}` |
| Status fields | signed-in `GET /api/status`: `nearbyId` (own nearby id, or empty); `networkPath` there and in `/stats`: `lan`, `direct` or `relay:<region>` |
| Local hub API | this computer only, never the direct listener or through a proxy: `GET /api/hub/state?since=V`, `GET /api/hub/screen/picture/<ch>`, `GET /api/hub/chat/media/<contact>/<message>`, `GET /api/hub/face/<person>` (JPEG; `self`: the own one), `POST /api/hub/{prompt,friend,<service>/<action>}` (chat: `chat/{open,send,file,react,remove,fetch,fetch-stop,save,record,play,talk,ask,clear,block,unblock}`, `fetches` entries add `"speed"` (whole bytes/s, `0` unless running); `walkie/direct`; call: `call/{start,take,decline,end,signal,media}`, state `services.call` (`call/start` with `mode: "screen"` forwards to `live`); live: `live/{start,take,decline,end,signal,media,ask,say,stop}`, state `services.live` (adds `"want"` and `"what"` in `media`/`theirs`); clip: `clip/send`, state `services.clip`; face: `face/{set,clear}` (`set` `{data: base64 JPEG}`), `face` (sha) in `self`, `friends`, `asked`, `asks` and chat threads; node: `node/{set,clear,log,check,traffic}`, state `services.node`; CLI `ghostdesk node on\|off\|relay on\|off\|check\|traffic\|status\|log`, files in `~/.config/ghostdesk/node/` (`node.json`, `check.json`, `jobs/`, `done.json`, `node.log`); net: `net/{set,find,code,open}` (`code` → `{text,rows}`; `open` `{text}` → `{found:{id,name,user,relation}}`, with `friends` for a friend code of R5), state `services.net`, CLI `ghostdesk internet on\|off\|status`, `ghostdesk nearby find`, `ghostdesk nearby add <code>` and `ghostdesk code`, files `internet.json` and `dht-nodes`) (loopback + `X-GhostDesk-Local` key, `Host` `127.0.0.1`/`localhost`, and same `Origin` on `POST`; tickets, cookies, and `/hub/*` static serving removed; `POST /api/hub/ticket` returns 404) |
| Service names | full build: user unit `app-ghostdesk.service` (the desktop portal reads the application `ghostdesk` from it; `ghostdesk-host.service` is its old name, a link in the `.deb`); headless: `ghostdesk-headless.service` |
| Config directory | `~/.config/ghostdesk/` (portal restore tokens, local auth key, direct token, nearby key, account verifier and secret, paired and removed devices, friends, person key, chat history, walkie-talkie and shared-folder settings, `nearby-bluetooth-off`, `link-restore.json`, profile pictures in `faces/`, preferences) |
| Status `gamepad` field | `{ "available": bool, "reason": "" \| "missing" \| "permission" }` (Linux hosts) |
| Gamepad data channel | `0x20` connect `[type 1=Xbox, 2=PlayStation]`, `0x21` state (17 bytes), `0x22` disconnect |
| Stream presets | `game_720p60` (1280×720@60, 7 Mbps), `game_720p30` (1280×720@30, 4 Mbps), `native`, `saver`. The two 720p presets hold their exact frame rate; the others treat it as a maximum. Offers and live stream updates both take the optional preset field, and an optional boolean `steady` that overrides it. |
| Viewer quality | `saver` (1280×720, up to 30 fps, 2.5 Mbps) or `<resolution>-<refresh>`: `360p`, `480p`, `720p`, `1080p`, `native` with `30`, `60`, `auto`. Mbps at 30/60: 1.5/2.5, 2.5/4, 4/7, 8/14, `native` none; `auto` above 60 fps gets 1.4× the 60 value. Sent as preset `saver` or `native`, with `steady` true for 30 and 60 |
| A phone's live screen | LAN: longest side 1920, start 5, at most 12 Mbit/s, 60 pictures a second. Internet and nodes: 1280, 3 Mbit/s, 30. Port 443: 854 wide, 1.5 Mbit/s, 15. H.264 `640c` before `42e0` on the screen line only (`liveVideoTune` in `android/.../call/CallPeer.kt`) |
| Nearby sharing and services | TCP `7445`, DNS-SD `_ghostdesk-share._tcp`, a beacon on UDP `224.0.0.169:7445` and a search of each own /24; also Bluetooth LE (L2CAP) and a temporary direct Wi-Fi network through `nmcli` (`GHOSTDESK_NMCLI` replaces it); discovery, pairing, access grants, files, limits, who is let in and every service are in [`nearby-services.md`](../docs/nearby-services.md) |
| Calls on Android | `io.github.webrtc-sdk:android` 150.7871.10 (package `org.webrtc`, kept whole by R8), ABIs as above |
| Casting | `ghostdesk cast`, the hub page, and the Android app (source and player, Media3 1.8.0; ABIs `arm64-v8a`, `armeabi-v7a`, `x86_64`, the second for televisions); up to 5 receivers over a temporary HTTP server, paths in C9 of [`nearby-services.md`](../docs/nearby-services.md) |
| Android Bluetooth HID | "GhostDesk Remote", `SUBCLASS1_COMBO`, US keyboard layout (`PrintScreen` `0x46` + 8 left/right modifier DOM codes, zero-usage filtering). Report ids: 1 keyboard (8 bytes), 2 mouse (7), 3 consumer control (2), 4 gamepad (13) |
| Session modes | `open_physical`, `open_virtual_privacy`, `new_isolated` |

## Security and tenancy

| Item | Value |
|---|---|
| Auth mechanism | Tailscale peer identity OR Direct mode bearer/session token or access grant + loopback `X-Local-Key` for local CLI |
| Remote unlock | `POST /api/session/unlock` requires authenticated session + Origin check + rate limit (5 attempts / 60s) + PAM verify (`libpam.so.0` dlopen) + `explicit_bzero()` |
| Public routes | Static `web/` viewer assets, `GET /api/status` (redacted when unauthenticated in direct mode) |
| Irreversible actions | Release tagging/publishing, terminating isolated desktop sessions, package install |

## Experience

| Item | Value |
|---|---|
| Locales | `en` (default) + ported `web/i18n/*.json` (`fr`, `es`, `de`, `ja`, `ko`, `pt`, `zh-Hans`, `zh-Hant`) |
| Direction | `LTR` |
| UI kit | `icm/docs/ui-kit.md` (`icm/_rules/15-ui-consistency.md`); tokens in `icm/_rules/13-design-language.md` |
| Accessibility baseline | Keyboard navigation, ARIA labels/roles, `focus-visible` outlines, high-contrast `#E4E4E7` on `#111113` |

## Delivery

| Item | Value |
|---|---|
| Deployment target | Ubuntu 24.04+ / KDE neon `.deb` (`amd64`, `arm64`, full + headless CLI); Windows 10/11 `x64` |
| Ports and hostnames | Local HTTP `7442`, Tailscale Serve HTTPS `7443`, Direct mode `0.0.0.0:7442` (on by default, for private and Tailscale addresses until the owner chooses it); nearby sharing TCP `7445` (another free port when taken) mDNS UDP `5353` and the beacon UDP `7445`, all to be allowed in a firewall; while casting a temporary HTTP server on a free TCP port, to be allowed in a firewall for the local network only; while relaying UDP `3478` and `49160`–`49223` |
| Over the Internet (only while switched on) | UDP from port `7445` (any free one when taken) to the DHT (`router.bittorrent.com:6881`, `dht.transmissionbt.com:6881`, `dht.libtorrent.org:25401`), STUN (`stun.cloudflare.com:3478`, `stun.l.google.com:19302`) and other devices; TCP `443` (`wss`) to four of the relays (`relay.damus.io`, `nos.lol`, `relay.primal.net`, `nostr.mom`, `offchain.pub`, a setting) |
| Control link (only while a link is there, also with the switch off) | TCP `443` (`wss`) from the phone and the browser to `relay.damus.io`, `nos.lol`, `relay.primal.net`, `nostr.mom` (not the relay setting); UDP to the two STUN servers above and between phone and browser; the page is `https://faycalrafa.github.io/ghostdesk/r/` |
| Default branch | `main` |
| Version source | `VERSION` file at repo root; same value in `linux/CMakeLists.txt`, `desktop/package.json` and `android/app/build.gradle.kts` (`versionName`, plus a higher `versionCode`) |
| Host sync rule | Once a release/change is verified, always update this local host machine (`ghostdesk update` + restart daemon + icon sync, or `.deb` install) and confirm `ghostdesk status` shows the new version |
| Push policy | Local commits only unless owner explicitly asks to push |
| CI / Releases | `.github/workflows/ci.yml`, `.github/workflows/release.yml`, `.github/workflows/pages.yml` (pushing a bumped `VERSION` with `site/index.html` ready to `main` automatically verifies, builds, tags `v<ver>`, and publishes `.deb`, `install.sh`, Android `.apk`, `SHA256SUMS.txt`; manual `v*` tags and `workflow_dispatch` also supported; Windows `x64` jobs paused by owner request 2026-12-26; deploys `site/` to GitHub Pages) |
| Release watch | `gh run list --repo faycalrafa/ghostdesk -L 5` & `gh run watch <id> --repo faycalrafa/ghostdesk --exit-status` (on failure: `gh run view <id> --log-failed`, fix, re-verify, push again) |
| Crash / error alert bot | **Skipped by owner request** (do not wire Telegram bot) |
