# Master plan — The desktop does what the phone does

- Run slug: `desktop-parity` (the archive folder becomes `icm/_archive/runs/YYYY-MM-DD-desktop-parity/`)
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: approved 2026-12-28 by faycal

## Goal

3.2.0: the desktop app updates with the host, calls and controls as the phone does; both are reachable over the Internet by default; the way to each device is shown; people have a picture and one code that finds them; a clipboard icon on each own device; a control link from a phone to a browser.

## Inputs read

- `AGENTS.md`, `desktop/CONTEXT.md`, `android/CONTEXT.md`, `icm/docs/{reach,ui-kit,features,roadmap-todos}.md`, `icm/docs/features/{people,devices}.md`, `icm/_rules/{01,02,04,05,07,08,09,10,11,15}`
- `linux/src/services/gd_{call,call_serve,call_page,friends,services}.c`, `linux/src/net/gd_net_{page,people,link}.c`, `linux/src/nearby/{tr_card,tr_nearby_qr,tr_nearby_friend_service,tr_nearby_mesh}.c`, `tr_{person,reach,nearby,nearby_channel}.h`, `linux/src/host/{tr_ota,tr_host_hub,tr_host_nearby}.c`, `linux/src/tr_settings.c`, `shared/reach/lo_reach.h`
- `desktop/src/{main,shared,ui}` (devices, call, chat, settings, shell), `desktop/build.ts`, `.github/workflows/release.yml`
- `A/{call,reach,remote,screen}`, `A/nearby/{NearbyQr,NearbyJoin,NearbyServices,NearbyHub,NearbyFriendService}.kt`, `A/ui/{hub,call,qr,settings,shell}`, `A/data/{Models,SettingsRepository}.kt`

## How to read this plan

- `A/` = `android/app/src/main/java/com/ghostdesk/android/`, `AT/` = `android/app/src/test/java/com/ghostdesk/android/`, `D/` = `desktop/src/`.
- Each executor reads `AGENTS.md`, its slice, the contracts the slice names, and the files the slice lists.
- Caps: 500 lines; new files under 450. **At the cap now, never add a line:** `linux/src/nearby/tr_nearby.h` (500), `A/nearby/NearbyHub.kt` (499), `linux/src/services/gd_chat.c` (500). `gd_services.c` has room for about 20.
- A new `.c` file is added in `linux/CMakeLists.txt` to the main source list (beside `gd_call.c`) and to each test the slice names.
- Desktop strings: `python3 .blocks/i18n-add.py`, all nine languages. Android strings: English in Kotlin, in the same words.
- **V-desktop** = `(cd desktop && bun install --frozen-lockfile && bun run types && bun test && bun run build)`
- **V-linux** = `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -R '<tests>'`
- **V-android** = `cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug`
- Pass, unless a slice says more: exit 0 and 0 failures, then `python3 -I icm/_tools/check_caps.py` without a violation.
- Rollback, unless a slice says more: `git checkout -- <changed files>` and removal of the slice's new files.
- No test may contact a real relay, DHT or STUN server; use the fakes of `test_net`, `NetTest` and `.blocks/net-fakes.py`.

## Slice checklist

One version, defaults, ways
- [x] Slice 1 — Version, contracts, desktop updates itself
- [x] Slice 2 — Links and Internet on by default
- [x] Slice 3 — Linux and desktop: show the way
- [x] Slice 4 — Android: show the way

Calls and control
- [x] Slice 5 — Desktop: call and control buttons
- [x] Slice 6 — Android: own devices need no yes
- [x] Slice 7 — A friend's phone, both sides

Clipboard
- [x] Slice 8 — Clipboard service: Linux and desktop
- [x] Slice 9 — Clipboard service: Android

Person
- [x] Slice 10 — Linux: one code finds you
- [x] Slice 11 — Desktop: copy, paste, load code
- [x] Slice 12 — Android: copy, paste, load code
- [x] Slice 13 — Linux: profile pictures
- [x] Slice 14 — Desktop: profile pictures
- [x] Slice 15 — Android: profile pictures

Browser link and end
- [x] Slice 16 — The browser's control page
- [x] Slice 17 — Android: share a control link
- [x] Slice 18 — Docs, site, full checks

---

# Contracts

Slice 1 copies R10 to R15 word for word into `icm/docs/reach.md`. Numbers are big-endian.

## R10 — The way to a device

`route` of a device in `GET /api/hub/state`: `lan`, `direct`, `tailnet`, `bluetooth`; for the route `reach`: `node` when `through` is not empty, else `internet` when its link was made by R6, else `router` (R2). `""` for a device not in reach. A window treats an unknown word as `""`. Nothing changes between devices.

## R11 — Screen and control outside a call (extends R9)

- Mode `screen` from OWN: as in R9. A phone that is locked answers `locked`.
- Mode `screen` from FRIEND, asked side a **phone**: let in with `{"ring":true}`; nothing is sent before its owner agreed. `take` comes after the owner's yes **and** Android's. A no is `{"t":"no"}`. 45 s without either: `timeout`. A computer still answers `unpaired`: it is asked through `nearby/connect`.
- STRANGER: `unpaired`. A blocked friend: `hidden`.
- A side older than 3.2 answers a friend with `unpaired`; the caller then says "Update Lightsout on {name}."

## R12 — The service `clip`

- `args` `{"v":1,"type":"text/plain"|"image/png"|"image/jpeg","size":int}`; `accept` args `{"v":1}`. Judge: OWN only, else `unpaired`; other type or `size` 0: `invalid`; text above 262 144 bytes or picture above 12 582 912: `limit`; a picture over Bluetooth: `limit`.
- Packets `0xA0` of 1 to 65 536 bytes (4096 over Bluetooth), then `{"t":"end"}` → `{"t":"set"}` or `{"t":"no","why":"invalid"|"unavailable"}`; then the asker closes with `ended`. More bytes than `size`: `invalid`. Text must be UTF-8 without NUL; a picture must begin with the magic bytes of its type. `quiet` 15 s. One at a time for each device, else `busy`. Content is never logged or stored in a file.

## R13 — The code that finds a person

- Text: `lightsout://me/` + base64url without padding. At most 271 characters in all.
- Bytes: `[version 1][16 id][4 made at, Unix seconds][1 n][n user][1 m][m name][1 e][e × 6: IPv4, port][1 k][k × 22: 16 id of a node, IPv4, port][4 CRC-32 (IEEE) of all before]`. `n` 0 to 64, `m` 0 to 63, `e` 0 to 6, `k` 0 to 2; address `0.0.0.0:0`: not known.
- Addresses in this order: own networks, Tailscale, the public one of R6. Too long: shorten the name at a character border to 16 bytes, then drop nodes, then addresses from the end, then the name.
- A reader refuses another version, a wrong length or CRC, control characters, and addresses that are loopback, multicast, broadcast or `0.0.0.0` with a port.
- It holds no secret and gives nothing: it leads to an ordinary friend request (R4). It is not signed; every connection requires that the TLS key has this `id`.
- **Finding**: (1) the id is listed → found. (2) A `hello` to each private or Tailscale address, 3 s. (3) With `internet` on and a user: the search of R6 for user and first 16 digits of the id, with the public address and nodes of the code as its first endpoint record, 18 s in all. Found only when the id proved itself.

## R14 — The service `face`

- Picture: JPEG, 256 × 256, at most 49 152 bytes, no metadata. `sha`: SHA-256, 64 lower-case hex.
- Head `H` = `{"person":id,"sha":hex|"","at":s,"key":130 hex,"sig":hex}`; `sig` by the person key over `lightsout-face-v1\n` + person + `\n` + at + `\n` + sha. `sha` `""`: removed. The larger `at` wins; one more than 600 s ahead of the clock is refused.
- `args` `{"v":1,"head":H|null,"have":hex|""}`; `accept` args the same of the asked side. Judge: OWN, FRIEND, and an accepted contact; else `unpaired`; blocked: `hidden`. Not over Bluetooth (`limit`).
- After opening, each side whose picture the other lacks (`have` differs from its `sha`) sends it in packets `0xA8` of at most 65 536 bytes, then `{"t":"end"}`. The opener closes with `ended` once both ends came, or at once when nothing is missing.
- A head is taken only when `sig` is right and `key` has the id `person`, and that is the person of the device's card. From OWN also one's own head. Opened to each own device and friend in reach: after a change, when it appears and was not asked for 24 h.

## R15 — The control link

- Link: `https://faycalrafa.github.io/ghostdesk/r/#1` + 64 hex digits (32 random bytes, `S`). The part after `#` never leaves the browser. One link at a time; it works for 10 min until a browser was let in, then until the session ends or `Stop`.
- Keys, both sides: `K(c)` = the find keys of R6 with user `S` (the 64 digits) and code `c`; `c` = `0000000000000001` for the phone, `0000000000000002` for the page. Of each only `nostr` (receiver's key) is used. `E` = HMAC-SHA-256(`F` of the phone's `K`, `link`): AES-256-GCM key.
- Message: event kind `20445` with `p` = the receiver's x-only key, signed with a fresh key; content = base64 of `[12 random][ciphertext and 16-byte tag]`, additional data `phone` or `page` (who sends). Plain: JSON with `"s"` (16 hex, chosen by the page for each visit), `"n"` (from 1, each used once) and `"at"` (Unix seconds; older than 90 s: dropped).
- Relays: the first four of the usual list, on both sides. A phone with an own relay list uses the usual ones for the link.
- `{"t":"hello","name":≤ 40 characters}` from the page, every 4 s until answered → `{"t":"wait"}`, then `{"t":"no","why":"declined"|"busy"|"ended"|"timeout"}` or `{"t":"sdp","type":"offer","sdp"}` → `{"t":"sdp","type":"answer","sdp"}`; `{"t":"ice","c","mid","line"}` both ways, `{"t":"bye"}`.
- WebRTC, the phone offers: one video line `sendonly` (H.264 constrained baseline, then VP8) and the data channel `control`, ordered. STUN servers of R6. No sound.
- On `control`, binary, page → phone: `[kind][payload]` with the kinds `0x10`, `0x13`, `0x14`, `0x15`, `0x16` of C5. Phone → page: JSON `{"t":"size","w","h"}`, `{"t":"need","what":"accessibility"}`, `{"t":"locked","on":bool}`.
- The browser counts as a **friend** for every rule of C5: nothing on a locked phone, nothing in Lightsout's own windows.

---

## Slice 1 — Version, contracts, desktop updates itself

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts` | edit | `3.2.0`; `versionCode` 26 |
| `icm/docs/reach.md` | edit | add R10 to R15 |
| `D/main/pick.ts`, `D/main/boot.ts` | create | `pickApp`, entry |
| `desktop/build.ts`, `desktop/package.json` | edit | third bundle `boot`, `main` |
| `D/main/{main,calls}.ts`, `D/shared/{api,state}.ts` | edit | `built`, `system`, `restartApp`, `SystemState.stale` |
| `D/ui/shell/VersionBar.tsx` | create | `VersionBar` |
| `D/ui/shell/Shell.tsx`, `D/ui/words/*.json` | edit | bar above `LinkBar` |
| `.github/workflows/release.yml` | edit | OTA stage step (line 143) |
| `desktop/test/boot.test.ts` | create | — |

Read-only: `linux/src/host/tr_ota.c`, `linux/packaging/deb/build-desktop-deb.sh`, `D/ui/shell/LinkBar.tsx`.

**Edit instructions**

1. `pick.ts`: `pickApp(own: {version: string; electron: number}, read: (path: string) => string | null, base: string): {dir: string; version: string} | {stale: true} | null`. Reads `<base>/current/desktop/package.json` (`version`, `electronMajor`). `null` when the file is missing, is no JSON, `version` is not `x.y.z`, is not higher than `own.version`, or `<dir>/dist/main.cjs` cannot be read. `{stale: true}` when it is higher but `electronMajor !== own.electron`.
2. `boot.ts`: `base` = `GHOSTDESK_OTA_DIR`, else `$XDG_DATA_HOME/ghostdesk/ota`, else `~/.local/share/ghostdesk/ota` (the order of `gd_ota_base_dir`). `own.version` = `app.getVersion()`, `own.electron` = `parseInt(process.versions.electron)`. Sets `globalThis.lightsoutApp = {dir, version, stale}` and `require`s `<dir>/dist/main.cjs`, or its own `./main.cjs`. If the picked one throws while loading: load its own, with `stale: true`. Not packaged (`!app.isPackaged`): always its own.
3. `build.ts`: also bundles `boot` from `src/main/boot.ts`; the `require` of `main.cjs` stays dynamic. `package.json`: `"main": "dist/boot.cjs"`. `main.ts`: `built()` uses `lightsoutApp.dir` when set, `system()` reports its `version` and `stale`.
4. `SystemCalls.restartApp`: `app.relaunch(); app.exit(0)` after `tidyUp()`; throws "Lightsout is in a call." while `inCall`.
5. `VersionBar`: shown when `status.version` and `system.appVersion` differ. Not `stale`: `desk.versionRestart` = "Lightsout was updated to {version}. Restart the app to use it." with `desk.versionRestartDo` = "Restart app". `stale`: `desk.versionOld` = "This app is older than Lightsout {version}, so some things do not match." with `desk.versionGet` = "Get the update" → `openPage('release')`.
6. `release.yml`: before `tar`, copy `desktop/dist` to `${OTA_STAGE}/desktop/dist` and write `${OTA_STAGE}/desktop/package.json` `{"version","electronMajor","type":"module"}`, `electronMajor` from `desktop/node_modules/electron/package.json`; add `desktop` to the `tar` list. The desktop build step (now line 148) moves before the OTA step. The archive needs no new check: the host verifies its SHA-256 as before.

**UI** — Sibling: `D/ui/shell/LinkBar.tsx` · Recipe: a line on top · Components: `.linkBar`, `Button`.

**Do not touch** — `tr_ota.c` (it unpacks the whole archive already), signing, `build-desktop-deb.sh`.

**Verification** — V-desktop; `node --experimental-default-type=module --test tests/version.test.mjs`; `python3 -I icm/_tools/links.py`. `boot.test.ts` covers: missing, older, same, newer, damaged file, other Electron, missing `main.cjs`. Then `bash linux/packaging/deb/build-desktop-deb.sh --version 3.2.0 --out-dir dist && python3 .blocks/desktop-deb.py --deb dist/ghostdesk-desktop_3.2.0_amd64.deb`.

**Context Sync** — `desktop/CONTEXT.md` (`boot`, `pick`), `icm/_rules/09-deployment.md` §3 step 6 (the OTA brings the app; only a new Electron needs the `.deb`).

## Slice 2 — Links and Internet on by default

**Files** — `linux/src/tr_settings.{c,h}`, `linux/src/host/{tr_host.c,tr_host_http.c,tr_host_internal.h}`, `linux/src/net/gd_net_page.c`, `linux/tests/{test_wol,test_net}.c`; `A/data/{Models,SettingsRepository}.kt`, `A/ui/chat/ChatListScreen.kt`, `A/ui/account/AccountScreen.kt`, `D/ui/settings/{AccountDialog,DirectLink}.tsx`, words; `AT/SettingsTest.kt` (create); `icm/_rules/{05,11}`.

1. `tr_settings_resolve_direct_enabled(cfg, tailscale_installed)`: returns `cfg->enabled` when `has_enabled`, else `true`. The second parameter goes, with its callers.
2. `tr_direct_settings_t` gets `bool anywhere`. Read from `directNetwork.anywhere`; absent: equal to `has_enabled` (whoever chose it before keeps what works). Written by `write_settings_state_locked`. `POST /api/direct` with `enabled` true from the owner sets it to `true`.
3. `tr_host_http.c`, direct requests: when `!anywhere` and `req->peer_ip` is not loopback, 10/8, 172.16/12, 192.168/16, 169.254/16, 100.64/10, `fe80::/10` or `fc00::/7`: 403 "This link works in the same network only.", before the token is looked at, counted by `auth_rate_limit`.
4. `gd_net_page.c`, `load()`: `on` defaults to `true`; a stored `false` stays. A file that is there but cannot be parsed counts as `false`. Tests that start a host set `internet.json` to `{"on":false}` unless they test the net.
5. `AppSettings.internet` = `true`, new `internetTold: Boolean = false`. `parseSettings`: a file without the key `internet` gets `internet = true, internetTold = false`; the two damaged-file paths get `internet = false`. New installs set `internetTold = true` when the first start ends.
6. Android, above the chats, where the notification card stands and after it: while `internet && !internetTold && account != null`: "You can now be reached over the internet by people who know your username and device code." with `Turn off` and `OK`; both set `internetTold`. First start on both apps, under the username field: "With a username, people who know it and your device code can reach you over the internet. You can turn this off in Settings."
7. `icm/_rules/05` §8, first sentence: "On by default since 3.2.0 by the owner's decision (run `desktop-parity`); it sends nothing before an account exists. Off means no socket, name lookup or packet". `icm/_rules/11`: Direct mode on by default for private and Tailscale addresses.

**UI** — Sibling: the notification card of `ChatListScreen.kt` · Recipe: List · Components: the same card, `TextButton`.

**Do not touch** — the token's form, the rate limit, `who`.

**Verification** — V-linux with `test_wol|test_net|test_host_hub|test_tailhttp_guards`; V-android; V-desktop; `python3 .blocks/net-e2e.py --bin linux/build-hooks/ghostdesk-cli` (story `off` with a stored `false`). New assertions: unset → on with and without Tailscale; `203.0.113.5` refused, `192.168.1.5` and `100.100.1.1` let in; the settings file of 3.1 without `internet` → on and not told; a damaged one → off.

**Context Sync** — `linux/CONTEXT.md`, `android/CONTEXT.md`. **Rollback** — settings files stay readable by 3.1 (unknown keys are ignored).

## Slice 3 — Linux and desktop: show the way

Contract R10.

**Files** — `linux/src/nearby/{tr_reach.c,tr_reach.h}`, `linux/src/services/gd_services.c`, `linux/tests/{test_reach,test_host_hub}.c`; `D/shared/hub/link-model.js`, `D/ui/devices/{deviceModel.ts,DeviceList.tsx,PeopleRows.tsx,PersonPage.tsx}`, words, `tests/hub.test.mjs`, `desktop/test/devices.test.tsx`.

1. `bool tr_reach_is_wan(tr_nearby_t *n, const char *device_id)`: takes the reach lock, `true` when an open link of that device has `wan`. Never called with the engine's lock.
2. `gd_services.c`: `static const char *route_of(gd_services_t *s, const tr_nearby_device_t *d)`: `via_bluetooth` → `bluetooth`, `via_direct` → `direct`, `via_tailnet` → `tailnet`, `via_reach` → `node` / `internet` / `router` by R10, else `lan`. `tr_reach_is_wan` is `#pragma weak`: absent, `router`. Used in `add_devices`; offline ones keep `""`.
3. `link-model.js`: `ROUTES` = `{lan: 'hub.route.lan', tailnet: 'hub.route.tailnet', internet: 'hub.route.internet', router: 'hub.route.router', direct, bluetooth}`; `node` is not in it: the caller shows `desk.through`.
4. `stateLine(device)`: `Online · <way>`; with `through`: `Online · Through <name>`. `friendState` takes the friend's online devices and says the way of the first in the order `lan, direct, tailnet, internet, router, node, bluetooth`. `FriendRow` gets `way: string`.
5. `ownWays(app): string[]` in `deviceModel.ts`: `lan` when `system.addresses` is not empty, `tailnet` when `status.url` is set, `internet` when `services.net.state === 'ready'`, `bluetooth` when `ble.on && ble.state === 'ready'`. `OwnComputer` shows them after `who`, joined with ` · `; a click opens `Settings -> Over the internet` when `internet` is missing, else `privacy`.

**UI** — Sibling: `D/ui/devices/DeviceList.tsx` · Recipe: List · Components: `Row` `text`, footer `.ownComputer`. Strings: `hub.route.lan` "Local network", `hub.route.tailnet` "Tailscale", `hub.route.internet` "Internet", `hub.route.router` "Behind the router". States: offline shows no way; 60-character names cut the name, not the way.

**Do not touch** — `tr_nearby.h`, routes and their order, `GET /api/nearby`.

**Verification** — V-linux with `test_reach|test_host_hub`; V-desktop; `node --experimental-default-type=module --test tests/hub.test.mjs`; `python3 .blocks/desktop-shots.py --out dist/shots/ways --sizes 1180x760,420x640`. Assertions: each of the seven words from a made-up device; an unknown word → no way.

**Context Sync** — `desktop/CONTEXT.md`, `linux/CONTEXT.md`.

## Slice 4 — Android: show the way

Contract R10.

**Files** — `A/nearby/NearbyDiscovery.kt` (`NearbyRoute`), `A/reach/ReachService.kt`, `A/ui/hub/{HubDevices,PersonCard,PersonSheet,DeviceCard,HubParts}.kt`, `AT/{HubDevicesTest,ReachTest}.kt`.

1. `NearbyRoute` gets `wan: Boolean = false`; `NearbyRoute.reach(via, through, wan)`. In `ReachService` the device made in `link(...)` (line 114) and the live links (line 382) that came from it carry `wan = true`; equality of routes ignores nothing.
2. `hubBadge(device)`: `LAN` → "Local network" (also for a route with an outer address: "Behind the router"), `TAILNET` → "Tailscale", `REACH` → "Through {name}" with `via`, else "Internet" with `wan`, else "Behind the router"; the two others stay.
3. `through(...)` in `hubGroups` reads `route.through`, no longer the text of the badge. `HubPerson.way: String` = badge of the best online device in the order of Slice 3 step 4; `personStatus` for a friend: "Online · {way}".
4. `OwnCode` shows, under the code, the ways that are on: "Local network · Tailscale · Internet", from `NearbyHub.net.state` (`ready`), `ownTailnetAddress` and `mesh.ownIps()`.

**UI** — Sibling: `A/ui/hub/DeviceCard.kt` `StatusLine` · Recipe: List · Components: the present badge.

**Verification** — V-android; `HubDevicesTest`: one case for each word, and a friend with a Bluetooth and a Tailscale device says "Tailscale".

**Context Sync** — `android/CONTEXT.md` (`HubDevices`).

## Slice 5 — Desktop: call and control buttons

**Files** — `D/ui/devices/{quick.tsx (create),DeviceList,PeopleRows,PersonPage,DevicePage}.tsx`, `D/ui/devices/{deviceModel.ts,devices.css}`, words, `desktop/test/devices.test.tsx`; `A/ui/hub/{PersonCard,PersonSheet}.kt`, `A/AppNav.kt`, `AT/HubDevicesTest.kt`.

1. `quick.tsx`: `QuickControl({device, app})`: an `IconButton` `control`, label `desk.controlOf` = "Control {name}". Own phone → `act('callStart', device.id, 'screen')`; a computer → `control(device)` (moved here from `DevicePage.tsx`, which imports it). Hidden for a removed device and without `services.call` for a phone; disabled offline, during a call and while asking. `QuickCall({person, app})`: `IconButton` `call`, label `desk.call`, → `act('callStart', person.key)`; hidden for `person.old`; disabled during a call, or when offline and `services.net.on` is false.
2. `DeviceList`: each own device becomes `<div className="personLine"><Row …/><QuickControl …/></div>` (a button may not stand inside a `Row` with `onClick`). `FriendRows`: the same with `QuickCall`. `.personLine` allows two icon buttons; under 420 px both stay, the text is cut.
3. `PersonPage`: beside `Chat`: `Button icon="call"` "Call". Each of their devices that is a computer gets `QuickControl`; phones follow in Slice 7.
4. Android `PersonActions.onCall`, set in `personActions` to `NearbyHub.calls.call(person.key, viewModel::postMessage)` behind the same permission question as the call button in `ConversationView`; `PersonSheet`: `Call` and `Chat` as two `ActionTile`s in one line; not for `person.old`.
5. Desktop tile `live` for a phone is named `desk.control` "Control" on both apps ("See and control" goes); for a computer it stays "See live".

**UI** — Sibling: `StrangerRows` in `PeopleRows.tsx` · Recipe: List · Components: `Row`, `IconButton`, `Button`; at most one filled button.

**Do not touch** — `useCall.ts`, `desktop/src/ui/walkie/`.

**Verification** — V-desktop; V-android; shots `dist/shots/quick` at both sizes. Assertions: a click on the icon calls `callStart` with `('<id>', 'screen')` and does not open the page; a friend's icon calls `callStart` with the person's key; no `walkie*` call happens.

**Context Sync** — `desktop/CONTEXT.md`, `icm/docs/ui-kit.md` (row with quick actions).

## Slice 6 — Android: own devices need no yes

Contract R11, first line.

**Files** — `A/call/{CallState,CallService,CallHub,CallCapture,CallForegroundService}.kt`, `A/call/{PictureShare,OwnControl}.kt` (create), `A/remote/RemoteAccessibilityService.kt`, `A/data/Models.kt`, `A/ui/settings/RemoteSettings.kt`, `A/ui/call/ShareAsk.kt`, `AT/CallTest.kt`; `D/ui/call/useCall.ts`, words, `desktop/test/call.test.tsx`; `linux/src/services/gd_call_page.c` only if `locked` is not passed on as `why` (it is, by `on_close`).

1. `AppSettings.ownControl: Boolean = true`. `CallState.own: Boolean`, set in `opened()` from `ask.relation`. `judgeCall` gets `locked: Boolean`: mode `screen`, OWN and locked → `away("locked")`.
2. `ScreenTrack` (interface in `CallCapture.kt`): `val track: VideoTrack; val width: Int; val height: Int; fun close()`; `CallCapture` implements it; `CallHub.capture` has this type; `projecting` = `consent != null || capture is CallCapture`.
3. `PictureShare(engine, service, size, ended)`: a `SurfaceTextureHelper` and `VideoSource(isScreencast = true)`; draws each `picture()` of the accessibility service scaled to `captureSize` on `Surface(helper.surfaceTexture)` with `lockHardwareCanvas`, then recycles it. The next one 350 ms after the last arrived; on `ERROR_TAKE_SCREENSHOT_INTERVAL_TIME_SHORT` wait 1 000 ms and keep that pace. Three other failures in a row, a lock of the phone, or the service going off → `ended()`. Needs Android 11; below: step 4 c.
4. `OwnControl.decide(own, ownControl, hands, sdk, projectMedia): Way`: (a) `VIDEO` when all hold and `AppOpsManager.unsafeCheckOpNoThrow("android:project_media", uid, package) == MODE_ALLOWED`; (b) `PICTURES` when `sdk >= 30`; (c) `ASK` otherwise. `CallHub.follow`, on `RINGING_IN && screenMode && own`: `VIDEO` → the accessibility service starts `CallShareActivity`, whose present flow gets the consent without a question; if none came within 3 s → `PICTURES`. `PICTURES` → `service.take()`, `PictureShare` as `SCREEN_LINE`, `tell()`. `ASK` → the present notification.
5. While `PictureShare` runs: notification "{name} controls this phone" with `Stop` (ends the look) and "Tap for smooth video" (opens `CallShareActivity`). `share(data)`: allowed when `capture` is null or a `PictureShare`; `projectionReady` puts the new track in the line first and closes the old one after 500 ms.
6. `RemoteSettings`: `SettingSwitchRow` "My devices need no yes", "Your own devices control this phone at once while it is unlocked. You always see a notification with Stop." Below it, while `PROJECT_MEDIA` is not allowed: "Smooth video without a question: connect this phone to a computer with adb and run" and, to copy, `adb shell appops set com.ghostdesk.android PROJECT_MEDIA allow` (the package name from `context.packageName`). Desktop: `endWords('locked')` = `desk.callLocked` "Unlock {name} first."

**UI** — Sibling: `A/ui/settings/RemoteSettings.kt` · Recipe: Settings · Components: `SettingsCard`, `SettingSwitchRow`, `CodeTextStyle`.

**Do not touch** — `judge` for friends (Slice 7), `RemoteTarget`, `FriendGuard`. No simulated tap on Android's question.

**Verification** — V-android; V-desktop. `CallTest`: own and unlocked → taken without `share`; locked → `locked`; switch off, hands off, Android 10 → waits as before; a friend never reaches `OwnControl`; the end closes the picture source; smooth video replaces pictures without ending the call. By hand on the Pixel 5 (Android 14), written to `changes.md`: both ways, pictures per second, and whether `PROJECT_MEDIA` spares the question. **If it does not:** `VIDEO` stays unused, its text goes from the settings, `PICTURES` remains; that is not a deviation.

**Context Sync** — `android/CONTEXT.md` (`call/`), `icm/_rules/05` §3 (own devices control an own phone without a question).

## Slice 7 — A friend's phone, both sides

Contract R11.

**Files** — `linux/src/services/gd_call_page.c` (`find_own`, `start`), `linux/tests/test_call.c`; `D/ui/devices/{quick,PersonPage}.tsx`, `D/ui/devices/deviceModel.ts`, `D/ui/call/{useCall.ts,CallBar.tsx}`, words, `desktop/test/{call,devices}.test.tsx`; `A/call/{CallState,CallService,CallCapture}.kt`, `A/ui/call/ShareAsk.kt`, `A/AppNav.kt`, `AT/CallTest.kt`.

1. `find_own` → `find_screen`: also takes a listed device with `friend_` and `type` `phone`. A friend's computer: 409 "Ask this computer with Control." The judge of Linux does not change.
2. Android `judgeCall`, mode `screen`: OWN as in Slice 6; FRIEND → blocked `hidden`, busy `busy`, else `LetIn {"ring": true}`; STRANGER `unpaired`. `CallService.start(contact, screen = true)` accepts a friend's phone.
3. `CallNotices`: for a friend "{name} wants to see and control this phone". `CallShareActivity`: for a friend first `Question("{name} wants to see and control this phone.", "Allow control")` with `Not now`, then the accessibility page when it is off, then Android's question. `Not now`, a refused projection or 45 s → `hangUp()`, which sends `no`. Before that nothing is taken: no picture, no size.
4. The app on screen shows the same `Question` at once instead of the notification.
5. Desktop: `deviceTiles`: `live` (named "Control") also for `relation === 'friend' && type === 'phone'`; `QuickControl` in `PersonPage` for phones; while ringing `useCallTime` says `desk.askingName`. `endWords` in mode `screen`: `declined` → `desk.controlRefused` "{name} did not allow it.", `unpaired` → `desk.updateApp`, `timeout` → `desk.callUnanswered`. Android: `onLive` also for a friend's phone, same words.

**UI** — Sibling: `A/ui/call/ShareAsk.kt` · Recipe: Dialog · Components: the present `Question` with `rememberSettled` and `DialogCover`.

**Do not touch** — `RemoteTarget`: `calls.controls(device)` already lets in whoever was allowed, with a friend's limits.

**Verification** — V-linux with `test_call`; V-desktop; V-android. Assertions: friend's phone rings and nothing is sent before the yes; no → `declined`; stranger `unpaired`; blocked `hidden`; a friend's computer 409; control ends with the call.

**Context Sync** — `icm/docs/features/people.md` (Friends: what it allows).

## Slice 8 — Clipboard service: Linux and desktop

Contract R12.

**Files** — `linux/src/services/gd_clip.{c,h}` (create), `gd_services.c` (one `#pragma weak`, one line in `gd_services_new`), `linux/CMakeLists.txt`, `linux/tests/test_clip.c` (create); `D/main/{calls,main,clip}.ts` (`clip.ts` create), `D/shared/{api,state}.ts`, `D/ui/devices/quick.tsx`, `DevicePage.tsx`, `D/ui/parts/Icon.tsx`, words, `desktop/test/devices.test.tsx`.

1. `gd_clip.c`: service `clip` (R12), at most 4 transfers, bytes in memory only, wiped with `OPENSSL_cleanse` before `free`. When complete: `tr_clipboard_write(mime, data, len)` of `linux/include/tr_input.h`, text as `text/plain;charset=utf-8`; not 0 → `unavailable`.
2. Actions: `POST /api/hub/clip/send` `{"id","type","data": base64}` for text, `{"id","type","path"}` for a picture; the path must be a regular file of this user in the runtime folder `ghostdesk-clip`, opened with `O_NOFOLLOW`. Own device in reach only, else 409 "{name} is not in reach.". State `services.clip`: `{"sends":[{"id","device","state":"sending"|"done"|"failed","why"}]}`, the last 8, each for 10 s.
3. `D/main/clip.ts`: `clipSend(id)`: `clipboard.readImage()` not empty → PNG into the runtime folder (0700, file 0600, deleted after the answer); else `readText()`. Nothing: "The clipboard is empty." Above the limit: "This is too large for the clipboard." The page never sees the content. It is a `SystemCalls` entry, for the window's own page only.
4. `QuickPaste({device})`: `IconButton` `paste` (new path in `PATHS`: a clipboard with an arrow into it), label `desk.pasteTo` "Paste to {name}'s clipboard", on each own device's row and as a tile on its page; disabled offline. Result by `say()`: `desk.pasted` "Pasted to {name}", or the reason; `unpaired`, `invalid` and an unknown service → `desk.updateApp`.
5. `test_clip.c`: text, picture, too large, wrong magic, NUL in text, more bytes than said, friend and stranger refused, second at once `busy`, over Bluetooth a picture `limit`.

**UI** — Sibling: `quick.tsx` of Slice 5 · Components: `IconButton`; two icons at most in a row.

**Do not touch** — the viewer's clipboard (`tr_host_clipboard.c`), `/api/clipboard`.

**Verification** — V-linux with `test_clip`; V-desktop.

**Context Sync** — `linux/CONTEXT.md`, `desktop/CONTEXT.md`, `icm/_rules/11` (hub API: `clip/send`).

## Slice 9 — Clipboard service: Android

Contract R12.

**Files** — `A/clip/ClipService.kt` (create), `A/nearby/{NearbyExtras.kt (create),NearbyHub.kt}`, `A/ui/hub/{DeviceCard,LargeDeviceCard,DeviceSheet,HubClipboard}.kt`, `A/AppNav.kt`, `AT/ClipTest.kt` (create), `AT/DeviceSheetTest.kt`.

1. `NearbyExtras`: makes and registers `ClipService`, later `FaceService` (Slice 15) and `BrowserLinks` (Slice 17), so that `NearbyHub.kt` gets only `val extras` and one call. Its size stays at or under 499: join the two one-line comments of the life-cycle part.
2. `ClipService`: R12 both ways. Taking: `ClipboardManager.setPrimaryClip` on the main thread; a picture through the present `FileProvider` from `cacheDir/clip/` (one file, replaced each time). On Android 13 and newer marked `EXTRA_IS_SENSITIVE`. Toast "Pasted from {name}" while the app is on screen.
3. Sending: read only from a tap while the app has the focus (Android gives it no other time). `pastePhoneClipboard` for computers stays for peers without the service: `invalid` or `unavailable` → the present way through a grant.
4. `HubActions.onPaste` for every own device in reach, phones too. `DeviceCard`: `IconButton(Icons.Outlined.ContentPaste)`, description "Paste to {name}'s clipboard", before `CardMenu`, only with `item.own && item.device != null`; the row of the sheet stays for saved computers. `LargeDeviceCard`: the same icon beside the menu.

**UI** — Sibling: `RadioMark`/`CardMenu` in `DeviceCard.kt` · Components: `IconButton`, `tvFocus`; not shown on a TV.

**Verification** — V-android; `ClipTest` with the cases of `test_clip.c`; `python3 .blocks/nearby-e2e.py --android` with a new step `clip` (add it to `.blocks/nearby-e2e.py`).

**Context Sync** — `android/CONTEXT.md` (`clip/`, `NearbyExtras`).

## Slice 10 — Linux: one code finds you

Contract R13.

**Files** — `linux/src/nearby/{tr_invite.c,tr_invite.h}` (create), `tr_nearby_mesh.{c,h}`, `tr_nearby_friend_service.c`, `tr_nearby_friends.h`, `linux/src/net/{gd_net_invite.c (create),gd_net.h,gd_net_page.c,gd_net_people.c}`, `linux/src/cli_net.c`, `linux/CMakeLists.txt`, `linux/tests/{test_invite.c (create),test_net.c}`, `tests/fixtures/invite.json` (create).

1. `tr_invite.h`: `tr_invite_t {char id[33]; int64_t at; char user[64], name[64]; tr_invite_ep_t ep[6]; size_t ep_count; struct {char id[33]; tr_invite_ep_t ep;} node[2]; size_t node_count;}`; `bool tr_invite_text(tr_invite_t *v, char out[272])` (shortens as R13 says) and `bool tr_invite_parse(const char *text, tr_invite_t *out)`: white space around and inside the text is taken away first, since chats break lines.
2. Fixture, read by C and Kotlin: full code, no user, 63-byte name with an emoji at the cut, 6 addresses and 2 nodes, and refused ones: wrong CRC, cut, version 2, loopback address.
3. `void tr_nearby_mesh_invite(tr_nearby_t *n, uint32_t addr, uint16_t port)`: `add_hint_locked` with `tailnet` by `tr_nearby_in_tailnet_range`, only for shareable LAN or Tailscale addresses, then wakes the loop as `tr_nearby_mesh_hint` does.
4. `gd_net_invite.c`: actions `net/code` → `{"text","rows"}` (rows as `nearby/qr` gives them; addresses from `tr_nearby_mesh_fill_hello`, then `lo_net_outside`; nodes from `tr_reach_peers` with `node`) and `net/open` `{"text"}` → `{"found":{"id","name","user","relation"}}`. It works with `internet` off, then without step 3 of R13. `gd_net_target_search` gets an optional first record (`ep`, `ep_count`), sets `has_record` and, for `k` nodes, their ids as wanted.
5. `net/open` with a `lightsout://add` text: `k=f` → hello to its addresses, then `tr_nearby_friend_ask_code(n, id, token, …)` (new: `message()` with a `token`) → `{"friends":true,"found":…}`; `k=d` → 409 "This code puts a phone into an account. Scan it with the phone."
6. Errors: not a code 400 "This is not a Lightsout code."; damaged 400 "This code is not complete. Copy it again."; own 409 "This is your own code."; own device 409 "That is already one of your devices."; hidden 409 "This device is hidden, so a code cannot reach it."; not found 404 "{user} cannot be reached now.". CLI: `ghostdesk code`, `ghostdesk nearby add <code>`.

**Do not touch** — R5 texts and tokens, who may connect to us, `shared/MiniQr.*`.

**Verification** — V-linux with `test_invite|test_net|test_nearby_qr|test_nearby_mesh`; then the hooks build and `python3 .blocks/reach-e2e.py --bin linux/build-hooks/ghostdesk-cli` and `net-e2e.py` with a new story `code`: two hosts in different networks meet by a code whose addresses are wrong.

**Context Sync** — `linux/CONTEXT.md`, `icm/_rules/11` (hub API), `icm/_rules/05` §8 (what a code tells its reader: the addresses).

## Slice 11 — Desktop: copy, paste, load code

**Files** — `desktop/package.json`, `desktop/bun.lock` (`jsqr` 1.4.0, Apache-2.0), `THIRD_PARTY_LICENSES.md`, `linux/packaging/deb/build-desktop-deb.sh` (its licence), `D/ui/devices/{AddPerson.tsx (create),FindPerson,DeviceList}.tsx`, `D/ui/qr.ts` (create), `D/ui/settings/AddCode.tsx`, `D/main/{calls,main}.ts`, `D/shared/api.ts`, words, `linux/packaging/ghostdesk-desktop.desktop`, `desktop/test/{settings,devices}.test.tsx`.

1. Calls `netCode()` and `netOpen(text ≤ 1024)`, 20 s. `SystemCalls.pasteCode()` returns the clipboard's text only when it holds `lightsout://`, else an error "There is no Lightsout code in the clipboard."
2. `qr.ts`: `readQr(blob): Promise<string | null>`: `createImageBitmap`, longest side at most 1600, then `jsQR` with `inversionAttempts: 'attemptBoth'`; when nothing is found once more at 800. At most 20 MB.
3. `AddPerson` takes the place of `FindPerson` behind `personAdd`: `Tabs` `desk.addCode` "Code" | `desk.addName` "Username" (the present form). Code: a text field `desk.codeField` "Lightsout code", `Button` `desk.pasteCode` "Paste", `Button` `desk.loadQr` "Load a QR picture" (file input `image/*`); a picture can be dropped on the dialog or pasted with Ctrl+V. A readable code searches at once: "Looking for {name}…" → name, code, way, `desk.addAsFriend`. A picture without a code: `desk.noQr` "There is no QR code in this picture."
4. `AddCode` gets a third tab, first and chosen: `desk.myCode` "My code": the QR picture, `desk.copyMyCode` "Copy my code", and the note "Anyone with this code sees your username and your current addresses, and can ask to be your friend." Without `net/code`: the sentence of the host. `OwnComputer`: `IconButton` `copy` "Copy my code" beside the device code.
5. `ghostdesk-desktop.desktop`: `MimeType=x-scheme-handler/lightsout;`, `Exec=… %u`. `main.ts`: a `lightsout://` argument at the start or in `second-instance` opens `AddPerson` with that text; nobody is asked without a click.

**UI** — Siblings: `D/ui/devices/FindPerson.tsx`, `D/ui/settings/AddCode.tsx` · Recipes: Dialog, Settings · Components: `Dialog`, `Tabs`, `.field`, `Button`, `QrCode`.

**Do not touch** — `mayUseMedia` (no camera outside a call), the content policy.

**Verification** — V-desktop; `readQr` on three pictures made in the test from `QrCode` rows (plain, 40 % size on a chat screenshot, inverted) and one without a code; shots `dist/shots/code`. Bundle growth under 150 KB.

**Context Sync** — `desktop/CONTEXT.md`, `icm/docs/ui-kit.md`.

## Slice 12 — Android: copy, paste, load code

Contract R13.

**Files** — `A/nearby/{Invite.kt (create),NearbyJoin.kt,NearbyMesh.kt}`, `A/reach/{NetPeople,NetHub}.kt`, `A/ui/qr/{QrScanScreen,QrShowScreen,QrPicture.kt (create)}.kt`, `A/ui/hub/{FindPersonSheet,HubScreen,HubViewModel}.kt`, `A/{AppNav,AppRoutes,MainActivity}.kt`, `android/app/src/main/AndroidManifest.xml`, `AT/{InviteTest.kt (create),NetTest,NearbyQrTest}.kt`.

1. `Invite.text/parse` as `tr_invite.c`, against `tests/fixtures/invite.json`. `NearbyQrDesk.code()` makes the own code; `NearbyQrDesk.open(text, done)` does R13's finding (`mesh` hints, then `net.find` with a first record) for `me` and calls `add` for `add` texts.
2. `readQrPicture(context, uri): String?` in `QrPicture.kt`: decoded with `ImageDecoder` (`BitmapFactory` below Android 9) to at most 1600 px, `HybridBinarizer` with `TRY_HARDER`, then inverted, then at 800 px. At most 20 MB.
3. `QrScanScreen`: under the camera `TextButton` "Load from a picture" (`PickVisualMedia`, no permission) and "Paste a code"; both work when the camera is not allowed. Results go through the present `read(text)`, which now takes both forms; a `me` code shows name, code and `Add as a friend` before anything is sent.
4. The `+` menu: "Scan or load a QR code", "Paste a code", "My code", "Add by username", "Add by link". `QrShowScreen` gets the segment "My code", first, with `Copy` and `Share` (Android's Share menu: the text); the note of Slice 11 step 4.
5. Manifest: host `me` beside `add` for `lightsout`. `ACTION_SEND` with one picture: the share dialog gets the row "Look for a QR code in it"; a shared text that is a code opens the question of `QrLinkQuestion`. Nothing is sent without a tap.

**UI** — Siblings: `QrScanScreen.kt`, `QrShowScreen.kt` · Recipes: Detail, Sheet · Components: `PageBar`, `Segments`, `TextButton`, `AppSheet`.

**Verification** — V-android; `InviteTest` on the fixture; `readQrPicture` as an instrumented test in `androidTest/QrPictureTest.kt` (three pictures as in Slice 11); `python3 .blocks/net-e2e.py --bin linux/build-hooks/ghostdesk-cli --android` with the story `code`.

**Context Sync** — `android/CONTEXT.md` (QR codes).

## Slice 13 — Linux: profile pictures

Contract R14.

**Files** — `linux/src/services/{gd_face.c,gd_face.h,gd_face_store.c}` (create), `gd_services.{c,h}`, `gd_friends.c` (`add_head`), `linux/src/host/tr_host_hub.c`, `linux/CMakeLists.txt`, `linux/tests/test_face.c` (create), `tests/fixtures/face.json` (create).

1. Store: `~/.config/ghostdesk/faces/` (0700): `<person>.jpg` and `<person>.json` (the head), 0600, written with a temporary file and `rename`. Own and at most 256 others; the oldest that is no friend's goes first. A friendship that ends deletes both files.
2. `bool gd_face_jpeg_ok(const uint8_t *d, size_t len)`: `FF D8 FF`, a frame header `C0` or `C2` with 256 × 256 and 1 or 3 components, no `APP1` to `APP15` and no comment, end `FF D9`, at most 49 152 bytes. Checked for own and foreign ones, before storing.
3. Service `face` (R14) on the engine; a thread looks every 5 s who is due (own devices and friends in reach). Signature with `tr_person_sign`; check with the functions of `tr_card.c`. An own head from an own device with a later `at` replaces the own picture. When the person key changes (`tr_person_drop`), the own head is signed anew with `at` now.
4. Actions `face/set` `{"data": base64 JPEG}` (400 "This picture cannot be used.") and `face/clear`. State: `"face": sha|""` in `self`, in each `friends`, `asked` and `asks` entry and in each chat thread. `gd_services.h`: `bool gd_services_face(gd_services_t *s, const char *person, gd_chat_media_fn fn, void *user)`.
5. `GET /api/hub/face/<person>` in `tr_host_hub.c`: `image/jpeg`, `Cache-Control: no-store`; unknown: 404.

**Do not touch** — the person card and `tr_card_parse`; an extra field would lock out 3.1.

**Verification** — V-linux with `test_face|test_host_hub|test_person`. `test_face`: both directions, removal, wrong signature, a head for another person, `at` in the future, 50 KB, 512 px, with EXIF, stranger refused, own devices end with the same picture.

**Context Sync** — `linux/CONTEXT.md`, `icm/_rules/11` (hub API, config folder), `icm/_rules/05` §3.

## Slice 14 — Desktop: profile pictures

**Files** — `D/ui/parts/{Avatar.tsx,Face.ts (create)}`, `D/ui/theme/parts.css`, `D/ui/settings/{Account.tsx,FaceDialog.tsx (create)}`, `D/ui/{devices/PeopleRows,devices/PersonPage,chat/ChatList,chat/Thread,call/CallPage,call/Ringing}.tsx`, `D/main/{calls,host,main}.ts`, `D/preload/preload.ts`, `D/shared/{api,state}.ts`, words, `desktop/test/{settings,chat}.test.tsx`.

1. `bridge().face(person): Promise<Uint8Array>` on a new channel `ghostdesk:face`, like `media` (`fetchMedia`, at most 49 152 bytes). `Face.ts`: `useFace(person, sha)`: object URLs kept by `sha`, at most 200, revoked when they leave.
2. `Avatar` gets `person?: string` and `face?: string`; with both an `<img alt="">` fills the circle (`object-fit: cover`); until it is there, or on failure, the letter stays. Used where the kit's table says "a person". `Ringing` uses `Avatar` instead of the `call` tile.
3. `Account`, first card: `Avatar`, name, `desk.facePick` "Choose a picture", and `desk.faceRemove` "Remove" when there is one; note: "Your devices and your friends see it."
4. `FaceDialog`: the chosen file (`image/*`, at most 10 MB) in a square of 256 px; drag moves it, a slider and the arrow and +/− keys zoom from 1 to 4; `Save` draws a 256 × 256 canvas and encodes JPEG at 0.85, then 0.7, 0.55 until it is within 48 KB. A canvas writes no metadata.

**UI** — Siblings: `D/ui/settings/Account.tsx`, `AccountDialog.tsx` · Recipes: Settings, Dialog · Components: `Card`, `Row` with `lead`, `Dialog`, `Avatar`; no new colour.

**Verification** — V-desktop; shots `dist/shots/face` with and without a picture, both themes. Assertion: 200 changes of `sha` leave at most 200 object URLs.

**Context Sync** — `desktop/CONTEXT.md`, `icm/docs/ui-kit.md` (`Avatar`, `FaceDialog`).

## Slice 15 — Android: profile pictures

Contract R14.

**Files** — `A/face/{FaceService,FaceStore,FacePicture}.kt` (create), `A/nearby/NearbyExtras.kt`, `A/ui/shell/Avatar.kt`, `A/ui/account/FaceCrop.kt` (create), `A/ui/settings/SettingsPages.kt`, `A/ui/hub/{PersonCard,PersonSheet,HubDevices}.kt`, `A/ui/chat/{ChatListScreen,ConversationView}.kt`, `A/ui/call/{RingScreen,CallScreen}.kt`, `AT/FaceTest.kt` (create).

1. `FaceStore` in `noBackupFilesDir/faces`, `FaceService` as `gd_face.c`, both against `tests/fixtures/face.json`; `faces: StateFlow<Map<String, String>>` (person → sha).
2. `Avatar(name, online, size, person = "")`: the picture from an `LruCache` of 64 decoded ones, off the main thread; the letter until then.
3. `AccountPage`, first card: picture, "Choose a picture" (`PickVisualMedia`), "Remove". `FaceCrop`: drag and pinch in a square, `Save`; the encoder of Slice 14 step 4 with `Bitmap.compress`. Rotation of the photo is applied first.
4. Notifications of messages and calls use the picture as large icon.

**UI** — Siblings: `AccountPage`, `PhotoScreen.kt` · Recipes: Settings, Detail · Components: `SettingsCard`, `PageBar`, `Button`.

**Verification** — V-android; `FaceTest` with the cases of `test_face.c`; `nearby-e2e.py --android` with a new step `face`, both directions.

**Context Sync** — `android/CONTEXT.md` (`face/`), `icm/docs/ui-kit.md`.

## Slice 16 — The browser's control page

Contract R15.

**Files** — `site/r/{index.html,r.css,main.js,link.js,relay.js,input.js}` (create), `site/r/vendor/secp256k1.js` (create), `THIRD_PARTY_LICENSES.md`, `site/CONTEXT.md`, `tests/control-link.test.mjs` (create), `tests/fixtures/control-link.json` (create).

1. `vendor/secp256k1.js`: the file `lib/esm/index.js` of `@noble/secp256k1` 1.7.1 (MIT) from `npm pack`, unchanged but for a first line `// cap-exception: vendored @noble/secp256k1 1.7.1, SHA-256 <of the original>`.
2. `link.js`, no DOM: `parseLink(hash)`, `findKeys(user, code)` (SHA-256 and HMAC of WebCrypto, labels of R6), `seal`/`open` (AES-GCM), `event(to, content)` (NIP-01 id, Schnorr with a fresh key), `readEvent`, `Session` (states `connecting`, `waiting`, `live`, `ended`; `n` and `at` rules).
3. `relay.js`: four `WebSocket`s, `REQ` with kind `20445`, `#p` and `since`; again after 2, 4 and 8 s; an event counts once by its id.
4. `input.js`: `pictureAt` and the packets of `D/shared/hub/remote-wire.js` for `0x10`, `0x13`, `0x14`, `0x15`, `0x16`; touch and mouse; a held finger repeated every 250 ms; at most 60 moves a second. Keys from a hidden text field, so that a phone's keyboard works.
5. Page: the hash is read once and taken out of the address bar with `history.replaceState`. States and words: "Connecting…", "Waiting for a yes on the phone…", the picture with `Back`, `Home`, `Recents`, `Keyboard`, `Full screen`, `End`; "The phone is locked.", "Not allowed.", "Somebody else is connected.", "This link no longer works. Ask for a new one.", "No direct way to this phone.", "This browser cannot do this.".
6. `<meta>` policy: `default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self'; media-src blob:; connect-src wss:; base-uri 'none'; form-action 'none'`; `referrer` `no-referrer`; `robots` `noindex`. No analytics, no storage, no foreign file. `pages.yml` publishes `site/` as it is.

**UI** — Sibling: `web/index.html` (look and tokens of `web/tokens.css`, copied as values into `r.css`) · one full-screen page, dark, usable at 360 px. English only, as the rest of `site/`.

**Do not touch** — `web/`, `site/index.html` (Slice 18).

**Verification** — `node --experimental-default-type=module --test tests/control-link.test.mjs tests/site.test.mjs`. The fixture has `S`, both key pairs, `E`, and one sealed message each way, made with `lo_find_keys` and checked in Slice 17 by Kotlin. Cases: wrong key, reused `n`, older than 90 s, a foreign event, a cut link.

## Slice 17 — Android: share a control link

Contract R15.

**Files** — `A/link/{BrowserLink,LinkWire,LinkPeer,LinkForegroundService}.kt` (create), `A/nearby/NearbyExtras.kt`, `A/call/{CallHub,CallCapture,PictureShare}.kt` (read `CallEngine` and `ScreenTrack`; `CallHub.engine` becomes `internal`), `A/remote/RemoteTarget.kt` (read-only: `RemoteSession`), `A/ui/link/LinkPage.kt` (create), `A/ui/hub/HubScreen.kt`, `A/{AppRoutes,AppNav,AppDialogs}.kt`, `android/app/src/main/AndroidManifest.xml`, `AT/BrowserLinkTest.kt` (create).

1. `LinkWire`: keys by `ReachNative.findKeys(S, "0000000000000001" / "…02")`, `E` with `Mac`; events by `nostrEvent` and `nostrRead`, subscription by `nostrReq` with the phone's `nostrPublic`; four own `RelayClient`s, only while a link is there. It works with `Reach me over the internet` off: making the link is the consent, and the page says so.
2. `BrowserLink` (state machine, no Android): `none`, `open` (until 10 min), `asked(name)`, `live(name)`, `ended(why)`. A `hello` while asked or live from another `s` → `no busy`; after a no the link ends. 60 s without an answer of the owner → `no timeout`, the link stays. `S` in memory only; a new link makes the old one void.
3. `LinkPeer`: `CallEngine.factory`, the phone offers one `sendonly` video line and the ordered data channel `control`; `preferredCodecs`; `size` after each rotation. 20 s without a connection → `ended("noway")`.
4. Input: one `RemoteSession(own = false, …)` with the hands, sound and lock of `remoteTarget`; packets of other kinds, or longer than 1 100 bytes, end the session. Accessibility off → `need`; the page then only shows the screen.
5. Order for the owner: `Share a control link` → the page; `Create link` → `Copy`, `Share`. A browser asks → "A browser ({name}) wants to see and control this phone." `Not now` / `Allow control` (`Question` of `ShareAsk.kt`, made `internal`), also as a notification → Android's question → the picture. Never `PictureShare`, and never without a yes, whatever `ownControl` says.
6. `LinkForegroundService`, type `mediaProjection`: "{name} controls this phone in a browser" with `Stop`. During a call: "End the call first."; a call that comes in during a link rings, and answering it ends the link.

**UI** — Entry: the `⋮` menu of Devices, "Share a control link", and `Settings -> Remote control` · Sibling: `A/ui/settings/InternetPage.kt` · Recipe: Settings · Components: `SettingsCard`, `PageRow`, `Button`. Text: "Whoever has this link can ask to see and control this phone from a browser. You say yes each time." States: no link, link with the time left, asked, live, ended with its reason. Not on a TV.

**Verification** — V-android; `BrowserLinkTest`: the fixture of Slice 16 both ways, expiry, second browser, no, reuse after the end, a forged packet, own-window guard. Then by hand, in `changes.md`: Firefox and Chrome on a computer in the same network, and a phone on mobile data; relays reached with `python3 .blocks/relay-check.py` first.

**Context Sync** — `android/CONTEXT.md` (`link/`), `icm/_rules/05` §8 (the control link: who learns what), `icm/_rules/11`.

## Slice 18 — Docs, site, full checks

**Files** — `icm/docs/features.md`, `icm/docs/features/{people,devices,host}.md`, `icm/docs/{roadmap-todos,history,ui-kit}.md`, `icm/docs/site-coverage.json`, `site/{index,features}.html`, `README.md`, `SECURITY.md`, every `CONTEXT.md` named above.

1. New catalog entries: "One Code", "Profile Picture", "Clipboard to a Device", "Control Link for a Browser"; changed: Friends, Calls, Remote Control, QR Pairing, Over the Internet, Direct link, Updates. `Tested` says what ran on real devices and what did not.
2. `site/`: What's new for 3.2.0, features, version; no `id="next"`. State plainly that reaching over the Internet is now on by default and how to turn it off.
3. `SECURITY.md`: defaults of 3.2.0, what a code and a control link give away, control of own phones without a question.
4. Run everything below; fix what a slice of this run broke; list by-hand checks that are still open in `verify.md`.

**Verification**

```bash
cmake -S tailrtc -B tailrtc/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DTAILRTC_CRYPTO_BACKEND=openssl && cmake --build tailrtc/build && ctest --test-dir tailrtc/build --output-on-failure -j9
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'
cmake -S linux -B linux/build-hooks -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF -DGHOSTDESK_TEST_HOOKS=ON && cmake --build linux/build-hooks && python3 .blocks/reach-e2e.py --bin linux/build-hooks/ghostdesk-cli && python3 .blocks/net-e2e.py --bin linux/build-hooks/ghostdesk-cli
node --experimental-default-type=module --test tests/*.test.mjs
python3 tests/web_smoke.py
(cd desktop && bun install --frozen-lockfile && bun run types && bun test && bun run build)
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8)
python3 -I icm/_tools/check_ui.py --base main --tokens web/tokens.css 'android/app/src/main/java/com/ghostdesk/android/theme/*.kt' 'android/app/src/main/java/com/ghostdesk/android/ui/ghost/*.kt' web/ghost.js web/ghost.css site/index.html
python3 -I icm/_tools/links.py
python3 -I icm/_tools/check_caps.py
python3 -I icm/_tools/check_icm.py
```

Pass when: each exits 0; 0 failures; `"ok": true` from `check_ui.py`.

## Final gated step (irreversible — fresh explicit approval required)

- [ ] Push to `main`, which releases 3.2.0, and watch CI, Release and Pages until green.
- [ ] Update this computer: `ghostdesk update`, and **once** the new `ghostdesk-desktop` `.deb` with `sudo`: the app of 3.0.1 has no `boot.cjs` and cannot update itself. From then on the host brings it.

## Risks

- **Internet on by default** makes every device with an account talk to public DHT, STUN and relay servers. No two real devices have met over R6 yet (`features/devices.md`): try that before the release.
- **`PROJECT_MEDIA`** is not a public promise of Android and may change; pictures through the accessibility service are the fallback, at about 1 to 3 a second.
- **Without TURN** a call or control link fails between two routers that change ports, often on mobile data. The words say so; a computer as a node helps for calls, not for the browser link.
- **The control page** comes from GitHub Pages: whoever can change that repository could change the page. The owner's yes on the phone is the guard.
- **Code from the user's folder** is run by the desktop app (Slice 1), as the host does already; the archive's SHA-256 is checked by the host.
- Size: 18 slices. If it should ship sooner, slices 1 to 7 make a release of their own and answer the first half of the request.
