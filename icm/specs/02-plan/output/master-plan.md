# Master plan — GhostDesk 2.2.0: casting and Android TV

- Run slug: `cast-and-tv` (archive folder: `icm/_archive/runs/2026-12-26-cast-and-tv/`)
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: approved 2026-12-26 on the owner's blanket instruction (auto-decide, do not stop, test at the end)

## Goal

Cast from the Linux hub and from Android, make Android a receiver, and run GhostDesk on Android TV (2.2.0).

## Inputs read

`icm/docs/{cast-and-tv-plan,nearby-services}.md`; `linux/`, `android/`, `web/CONTEXT.md`; `icm/_rules/{01,02,04,07,11}`;
`linux/src/services/gd_cast*`, `gd_share_*`, `gd_services.c`, `linux/src/mdns/`; `web/hub/`; Android `nearby/`, `folders/`, `ui/hub/`,
`MainActivity.kt`, `AppNav.kt`, `AppRoutes.kt`, build files and manifest.

## Rules of this run

- Order is fixed; one fresh subagent per slice; commit locally after each passing slice.
- Slices compile only; tests are written where named and run in the last slice.
- Blockers are decided by the executor or orchestrator, recorded in `changes.md`, and the run continues (owner
  instruction). A file a slice needs but does not name may be edited when the edit is recorded there.
- No real-device, push, tag, release or host update inside a slice.

## Slice checklist

- [x] Slice 1 — Version 2.2.0 and Linux file picker
- [x] Slice 2 — Hub cast page and bar
- [x] Slice 3 — Android cast cache and source
- [x] Slice 4 — Android playlists, server, player assets
- [x] Slice 5 — Android cast service and clock
- [x] Slice 6 — Android player and receiving
- [x] Slice 7 — Android cast screen and control
- [x] Slice 8 — Android share and link intents
- [x] Slice 9 — Android TV manifest and mode
- [x] Slice 10 — TV form from phone to hub
- [x] Slice 11 — TV start screen
- [x] Slice 12 — Remote focus: chat, settings, walkie
- [x] Slice 13 — Remote keys and wide layout
- [x] Slice 14 — Linux shares cast to asker
- [x] Slice 15 — Android folders play on TV
- [ ] Slice 16 — Docs, site, catalog, contexts
- [ ] Slice 17 — Test everything and fix failures

## Slice 1 — Version 2.2.0 and Linux file picker

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `VERSION, linux/CMakeLists.txt, android/app/build.gradle.kts` | edit | version |
| `linux/src/services/gd_cast_page.c` | edit | `gd_cast_action` action `pick`, `gd_cast_state` object `pick` |
| `linux/src/services/gd_cast_internal.h` | edit | `struct gd_cast`: picker fields |
| `linux/src/services/gd_cast.c` | edit | `stop`: cancel and join the picker |

**Edit instructions**

1. Set `VERSION` to `2.2.0`, the project version in `linux/CMakeLists.txt` to `2.2.0`, and in `build.gradle.kts` `versionName = "2.2.0"`, `versionCode = 16`.
2. In `struct gd_cast` add `pthread_t picker; bool picking; int pick; unsigned pick_n; char picked[PATH_MAX]; atomic_bool quitting;` with `enum { PICK_IDLE, PICK_OPEN, PICK_DONE, PICK_UNAVAILABLE }`.
3. In `gd_cast_page.c` add `pick_main` and `pick`, built as those of `gd_share_page.c` for one file: `kdialog --getopenfilename`, else `zenity --file-selection`, run with `tr_proc_capture_cancellable` and `&c->quitting`, time limit and size limit as there (define them locally). Accept only one absolute path without a newline shorter than `PATH_MAX`; anything else leaves `PICK_IDLE`. Call `gd_services_changed` after it ends.
4. Action `pick`: with the lock, run `pick(c)`; `PICK_UNAVAILABLE` returns 503 `unavailable`; else 200 with `{"n":pick_n}` written to `out`.
5. State: add `"pick":{"state":"idle"|"open"|"done"|"unavailable","n":uint,"path":string}`.
6. In `gd_cast.c` `stop`: set `quitting` before taking the lock and join `picker` when `picking`, before the mutex is destroyed.

**Do not touch**

- the cast protocol, `gd_share*.c`

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `gd_cast_page.c` about 270, `gd_cast.c` about 385. Services never include `panel/`.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git revert` the commit of this slice.

## Slice 2 — Hub cast page and bar

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `web/hub/cast-model.js` | create | `castState`, `timeText`, `castChoices`, `castWhyKey` |
| `web/hub/cast.js` | create | `mountCast(root, api, device)`, `mountCastBar(root, api)` |
| `web/hub/hub.js, web/hub/index.html, web/hub/hub.css` | edit | `HUB_TABS`, `render`, `#castBar` |
| `web/i18n.js, web/i18n/*.json` | edit | `hub.cast.*`, `hub.service.cast` |
| `tests/hub-cast.test.mjs` | create | the model |

**Edit instructions**

1. `cast-model.js` (no imports): `castState(service)` returns `{phase, title, playing, pos, dur, live, receivers, here}` with safe defaults for `undefined` (`here` is `playing_here`); `timeText(ms)` gives `m:ss` or `h:mm:ss`; `castChoices(devices)` returns online devices with relation `own` or `friend`, at most as given by the host order; `castWhyKey(why)` maps `drm, format, off, full, slow, unpaired, permission, unavailable, invalid, connection, refused, left` to `hub.cast.why.<word>`, else `""`.
2. `cast.js` `mountCast` (same shape as `mountAv`: returns `{update(device,state), leave()}`), all device text through `textContent`. Idle: button "Choose a file" (`cast/pick`, then copy `state.services.cast.pick.path` into the field when `pick.n` matches and state is `done`), a labelled text field for a path or link, one switch per device of `castChoices` with the shown device switched on, at most 5 switched on (a sixth stays off and shows `hub.cast.why.full`), button "Cast" posting `cast/start {devices:[id], what}`. Casting: title, `timeText(pos)` and `timeText(dur)`, play/pause (`cast/cmd {do}`), range input posting `cast/cmd {do:"seek",pos}` on change, -10 s and +10 s buttons (both hidden when `live`, as is the range), one line per receiver with name, state and `error`, a remove button (`cast/drop {device}`), an add button for the shown device when not a receiver (`cast/add {device}`), "Stop" (`cast/stop {}`). Phase `failed` shows `error`, or the key of `why`. Entries of `playing_here` show name, title and "Stop" (`cast/stop {channel}`).
3. `mountCastBar(root, api)` returns `{update(state)}`: hidden unless phase is `casting`; title, play/pause, "Stop". `index.html` gets `<div id="castBar" class="hubCastBar" role="region" hidden></div>` after `</main>`.
4. `hub.js`: import both; add tab `{id:"cast", label:"hub.cast.title", service:"cast"}` with the same `render`/`leave` pattern as `av`; call the bar's `update(problem ? null : state)` in `render`.
5. `hub.css`: `.hubCastBar` fixed at the bottom with the tokens of `web/tokens.css`, safe-area padding, touch targets at least 44 px, `padding-bottom` on the layout while it shows.
6. Write the strings (title, choose, link, devices, cast, stop, play, pause, seek, back10, forward10, add, remove, here, one per `why` word; `hub.service.cast`) in English and the eight locales and add them with `python3 .blocks/i18n-add.py --data <scratch json> --after hub.av.title`. Texts: `drm` "This service protects its videos. They cannot be cast."; `format` "That device cannot play this kind of file."; `full` "Five devices at most."; `slow` "This needs a faster connection than Bluetooth.".
7. Tests: state defaults, `timeText(0)`, `timeText(3723000) === "1:02:03"`, choices leave out strangers and offline devices, every `why` key exists in `web/i18n.js`.

**Do not touch**

- playlists, queues, `web/cast/`

**Verification**

```bash
node --check web/hub/cast.js web/hub/cast-model.js web/hub/hub.js
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `cast.js` about 260, `cast-model.js` about 90, `hub.js` about 365.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git revert` the commit of this slice.

## Slice 3 — Android cast cache and source

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/cast/CastNet.kt` | create | `castGet`, `castAddressClass`, `castUrlOk`, `castResolve` |
| `android/app/src/main/java/com/ghostdesk/android/cast/CastCache.kt` | create | `CastCache` |
| `android/app/src/main/java/com/ghostdesk/android/cast/CastSource.kt` | create | `CastWhat`, `CastSource`, `CastFail` |
| `linux/src/services/gd_cast_net.c, gd_cast_source.c, gd_cast_cache.c` | read only | the rules to copy |

**Edit instructions**

1. `CastNet.kt`: `castUrlOk` (http/https, host, no user info, no control characters, at most 4096); address classes PUBLIC, PRIVATE, REFUSED with the ranges of `gd_cast_net.c` (loopback and link-local refused); `castGet(url, allowPrivate, range, cancelled)` resolves the host, checks every address, connects a `Socket` to the checked address, for https wraps it with `SSLSocketFactory.createSocket(socket, host, port, true)`, sets SNI and endpoint identification `HTTPS`, speaks HTTP/1.1 GET with `Connection: close`, reads identity and chunked bodies, follows at most 5 redirects, checking each.
2. `CastCache(dir: File, blocks: Int)`: 1 MiB blocks in one file under `cacheDir/cast`, least recently used out first; `blocks = min(512, max(1, usableSpace / 2 / MiB))`; `read(source, offset, into, off, len): Int` (0 past the end, -1 on failure, stops at a block end), thread safe; `close()` deletes the file.
3. `sealed interface CastWhat { data class Content(uri: Uri, name: String); data class Address(url: String) }`. `class CastFail(reason: String, sentence: String)` with reasons `connection`, `unavailable`, `drm`.
4. `CastSource.open(context, what, cache, cancelled, progress)`: content through `openAssetFileDescriptor(uri,"r")`; if it has no length or cannot seek, copy to `cacheDir/cast` first, reporting bytes, fail "Not enough free space on this phone." when it does not fit. Address: first request with a range; `text/html` fails with "This is a web page, not a video. Cast it from a computer with yt-dlp."; a server without ranges is spooled as in `gd_cast_source.c`. Fields `id, size (-1 unknown), type (from the same fixed table), playlist`; `read`, `text(): Triple<String, String, Boolean>?` (text up to 4 MiB, base address, allowPrivate), `close`.

**Do not touch**

- `web/cast/**`, `linux/**`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `CastNet.kt` about 220, `CastSource.kt` about 260, `CastCache.kt` about 210. `cast/` imports nothing from `ui/`.

**Context Sync and rollback**

- Sync: none (slice 5 writes `android/CONTEXT.md`).
- Rollback: `git revert` the commit of this slice.

## Slice 4 — Android playlists, server, player assets

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/cast/CastHls.kt` | create | `CastHls` |
| `android/app/src/main/java/com/ghostdesk/android/cast/CastServer.kt` | create | `CastServer`, `CastServerOps` |
| `android/app/build.gradle.kts` | edit | `sourceSets` assets |
| `android/app/src/test/java/com/ghostdesk/android/CastRelayTest.kt` | create | relay cases |
| `linux/src/services/gd_cast_hls.c, gd_cast_http.c, gd_cast_http.h, linux/tests/test_cast_relay.c` | read only | behaviour to copy |

**Edit instructions**

1. `CastHls(open: (url, allowPrivate) -> CastSource)`: `drm(text)` as `gd_cast_hls_drm`; `rewrite(text, base, allowPrivate, prefix): String?` turns every address into a number, at most 4096 entries; `part(n): CastSource?`; three failures in a row make `dead` true.
2. `CastServer(source, cache, hls, ops) : Closeable`: `ServerSocket(0)` on all interfaces, at most 24 threads and 4 requests per receiver, only GET, HEAD and `POST /c/<token>/state`, head at most 8 KiB within 10 s, state body at most 1024 bytes with `Origin` of the page. Paths and headers as `gd_cast_http.c` (`Content-Type`, `nosniff`, `no-referrer`, `no-store`, single ranges, 416 otherwise). `add(address: InetAddress?): Pair<String, Int>?` (64 hex token from `SecureRandom`, null for a sixth), `bind(place, address): Boolean`, `remove(place)`, `port`, `reason` (`null`, `connection`, `drm`). Wrong token or address: 403. Tokens compared with `MessageDigest.isEqual`.
3. `CastServerOps { asset(name): ByteArray?; clock(place): String; state(place, body: String) }`.
4. In `android { sourceSets { ... } }` add `getByName("main").assets.srcDir("../../web/cast")`. The page needs `ghost.js` and `ghost.css`, which live in `web/`: add a `Copy` task `castAssets` from `../../web/ghost.js` and `../../web/ghost.css` into `layout.buildDirectory.dir("generated/castAssets")`, add that dir to the same source set, and make `preBuild` depend on it.
5. `CastRelayTest`: ranges (first, suffix, wrong give 416), wrong token and wrong address give 403, a sixth receiver is refused, `drm` detection, a rewritten playlist has only numbers, a redirect to loopback is refused.

**Do not touch**

- `web/**`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `CastServer.kt` about 310, `CastHls.kt` about 170.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git revert` the commit of this slice.

## Slice 5 — Android cast service and clock

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/cast/CastClock.kt` | create | `CastClock` |
| `android/app/src/main/java/com/ghostdesk/android/cast/CastService.kt` | create | `CastService`, `CastState`, `CastShown` |
| `android/app/src/main/java/com/ghostdesk/android/cast/CastSending.kt` | create | channels and server callbacks of the source |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyAsk.kt, android/app/src/main/java/com/ghostdesk/android/cast/CastHub.kt` | create | moved `askWho` body; `createCastService` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt, LinkHub.kt, NearbyChannel.kt, NearbyIdentity.kt` | edit | `cast`, `busy`, `peerAddress` |
| `android/app/src/test/java/com/ghostdesk/android/CastClockTest.kt` | create | the clock |
| `android/CONTEXT.md` | edit | `cast/` |
| `linux/src/services/gd_cast.c, gd_cast_link.c, gd_cast_page.c, gd_cast_internal.h, linux/tests/test_cast.c` | read only | C9 |

**Edit instructions**

1. `CastClock(playing, started, pos, at, dur)`: `pos(now)` and `act(what, pos, now): Boolean` exactly as `gd_cast_clock_pos` and `gd_cast_clock_do`. `CastClockTest` uses the numbers of the clock test in `test_cast.c`.
2. `NearbyLink` gets `internal val address: InetAddress? get() = plain.inetAddress`; `NearbyChannel` gets `val peerAddress: InetAddress? get() = link.address`.
3. `CastService(services, open, relationChecks, source and server factories) : NearbyServiceHandler`, `name = "cast"`, `override val requiresFast = true`. `judge`: STRANGER `unpaired`; args (port 1..65535, token 64 hex, title 1..200 bytes, kind video|audio|image) else `invalid`; 4 shown `full`; a device in the expected list (see `expect`) or OWN `LetIn`; FRIEND `AskOwner`.
4. Source side: `start(devices: List<NearbyDevice>, what: CastWhat): String?` (1..5, else "Five devices at most."; a running cast gives "Something is being cast already. Stop it first."), `add(device)`, `drop(id)`, `command(what, pos)`, `stop()`. Open source and server on a worker thread; for each device take a server place with no address, open the channel with args `port, token, title, kind, mime, live`, bind the place to `channel.peerAddress`, send `clock`. Timeouts 120 s before the page appears, 10 s silent, 90 s hidden, 2 s grace; `clock` every 5 s and on change. Handle `state`, `cmd`, `bye` as `heard()` in `gd_cast_link.c`. Assets from `context.assets`: `index.html` (name ""), `cast.css`, `cast.js`, `ghost.js`, `ghost.css`, `hls.light.min.js`.
5. Receiving side: `shown: StateFlow<List<CastShown>>` (channel id, peer id, name, title, kind, mime, live, url `http://<channel.peerAddress>:<port>/c/<token>/media`, ready = first `clock` arrived, playing, pos, dur); `report(channel, at, pos, dur)` sends `state`; `ask(channel, what, pos)` sends `cmd`; `stopShown(channel)` sends `bye`; `expect(deviceId)` allows one cast from it for 30 s. The url and token are never logged.
6. `state: StateFlow<CastState>(phase, title, kind, live, playing, pos, dur, receivers(id,name,state,why), why, error, copied, total)`; sentences per `why` as `sentence()` in `gd_cast_page.c`, plus `slow` = "Turn on \"Find devices without Wi-Fi\" and allow it, so a direct connection to <name> can open."
7. Move the body of `NearbyHub.askWho` into `NearbyAsk.kt` as a top-level function taking its values as parameters. Add `lateinit var cast: CastService` (private set), `cast = createCastService(context, services, trust::find, friendStore::find)`, `services.register(cast)`. In `LinkHub.kt` add `"cast"` to the `usesFast` set; `busy` in `NearbyHub.change` also counts `cast.state.value.phase` opening or casting.

**Do not touch**

- `linux/**`, Bluetooth rules in `NearbyServices.kt`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `CastService.kt` about 300, `CastSending.kt` about 200, `NearbyHub.kt` at most 500 (move, do not compress). `cast/` imports nothing from `ui/`.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md` gets the `cast/` bullet (file list, `requiresFast`, not run on a device).
- Rollback: `git revert` the commit of this slice.

## Slice 6 — Android player and receiving

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/ui/cast/PlayerActivity.kt` | create | player |
| `android/app/src/main/java/com/ghostdesk/android/cast/CastArrival.kt` | create | start or notify |
| `android/gradle/libs.versions.toml, android/app/build.gradle.kts` | edit | Media3 1.8.0 |
| `android/app/src/main/AndroidManifest.xml` | edit | `.ui.cast.PlayerActivity` |
| `android/app/src/main/java/com/ghostdesk/android/cast/CastHub.kt` | edit | call `CastArrival` |

**Edit instructions**

1. Add `media3 = "1.8.0"` and libraries `media3-exoplayer`, `media3-exoplayer-hls`, `media3-ui`; add them with `implementation`.
2. Manifest: activity `exported="false"`, `singleTask`, landscape not forced, `configChanges` as `ViewerActivity`.
3. `PlayerActivity` (extra `channel`): ExoPlayer on the url of the `CastShown`, MIME from the offer; follow the clock with the corrections of `web/cast/cast.js` (`correction`: over 1500 ms seek, over 300 ms speed 1.05 or 0.95); video and pictures fitted (picture: fetch with the player's own GET into a `Bitmap`, at most 40 MP); sound shows title and `GhostState` casting. Full screen, keep screen on. Touch controls play/pause, seek, 10 s steps through `ask`; keys: OK/Play-Pause toggles, left/right 10 s, Back ends with `stopShown`. Report `loading|playing|paused|ended|format|lost` every second and on change; a decoder error is `format`. Finish when the entry leaves `shown`.
4. `CastArrival`: when an entry becomes ready, start the activity if `NearbyHub` has the app on screen or `RemoteAccessibilityService` is on; otherwise a high-priority notification "<name> casts <title>" with "Play" (immutable `PendingIntent`, shown name as plain text), removed with the entry.

**Do not touch**

- Google Cast, DLNA, `ViewerActivity.kt`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `PlayerActivity.kt` about 300 (overlay in `ui/cast/PlayerControls.kt` if over 320), `CastArrival.kt` about 90.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md` is updated in slice 16.
- Rollback: `git revert` the commit of this slice.

## Slice 7 — Android cast screen and control

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/ui/cast/CastScreen.kt, android/app/src/main/java/com/ghostdesk/android/ui/cast/CastBar.kt, android/app/src/main/java/com/ghostdesk/android/cast/CastForegroundService.kt` | create | screens, service |
| `android/app/src/main/java/com/ghostdesk/android/AppRoutes.kt, AppNav.kt, ui/hub/DeviceCard.kt, ui/hub/HubScreen.kt` | edit | route `CAST`, `onCast`, bar |
| `android/app/src/main/AndroidManifest.xml` | edit | service `.cast.CastForegroundService` |

**Edit instructions**

1. `FeatureRoutes.CAST`, `CastScreen(id, onBack)`: "Choose a file" (`OpenDocument` for `video/*`, `audio/*`, `image/*`), a link field, device switches (own and friends present, the given one on, at most 5), "Cast"; while casting title, times, play/pause, slider, 10 s buttons (hidden when live), receivers with state and error and remove, "Stop"; copy progress while `copied < total`.
2. `CastBar()`: title, play/pause, stop, shown while phase is casting; `HubScreen` gets a slot `castBar` above the list; a tap opens the route. `HubActions.onCast` and menu entry "Cast" (icon `Icons.Outlined.Cast`) for own and friend devices not removed.
3. `CastForegroundService`: type `mediaPlayback`, started while phase is opening or casting, notification with title and "Stop", stops itself otherwise. Manifest entry `exported="false"`, `foregroundServiceType="mediaPlayback"` (the permission is already there).

**Do not touch**

- other routes and menu entries

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `CastScreen.kt` about 280, `CastBar.kt` about 100, `AppNav.kt` at most 440.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git revert` the commit of this slice.

## Slice 8 — Android share and link intents

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/ui/share/ShareTargetDialog.kt, android/app/src/main/java/com/ghostdesk/android/MainActivity.kt, AppNav.kt` | edit | `PendingShare`, "Cast" |
| `android/app/src/main/AndroidManifest.xml` | edit | `VIEW` filter |

**Edit instructions**

1. Manifest: on `MainActivity` an intent filter `VIEW`, categories `DEFAULT` and `BROWSABLE`, schemes `http` and `https`, types `video/*`, `audio/*`, `application/vnd.apple.mpegurl`.
2. `handleIncomingIntent`: `ACTION_VIEW` with `http(s)` data makes `PendingShare(text = url, castOnly = true)`.
3. A share is castable when it is one `content` file whose type starts with `video/`, `audio/` or `image/`, or text that `castUrlOk` accepts. `ShareTargetDialog` then shows "Send" and "Cast" as two choices (only "Cast" when `castOnly`); choosing "Cast" lists own and friend devices; a tap calls `NearbyHub.cast.start` and shows its problem sentence as a message. The `isOthersContent` check stays first; nothing starts without the tap.

**Do not touch**

- the share path for several files

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `ShareTargetDialog.kt` about 200, `MainActivity.kt` about 200.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git revert` the commit of this slice.

## Slice 9 — Android TV manifest and mode

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/AndroidManifest.xml` | edit | leanback, banner, features |
| `android/app/src/main/res/drawable/tv_banner.xml` | create | 320x180 ghost and name |
| `android/app/build.gradle.kts` | edit | `abiFilters` |
| `android/app/src/main/java/com/ghostdesk/android/tv/TvMode.kt` | create | `isTv`, `LocalTv` |
| `android/app/src/main/java/com/ghostdesk/android/data/SettingsRepository.kt` | edit | first start |

**Edit instructions**

1. Manifest: `uses-feature` `android.software.leanback`, `android.hardware.touchscreen`, `camera`, `microphone`, `bluetooth`, `wifi`, all `required="false"`; `android:banner="@drawable/tv_banner"`; `MainActivity` main filter also `LEANBACK_LAUNCHER`.
2. Add `armeabi-v7a` to `abiFilters`.
3. `fun isTv(context)`: `UiModeManager.currentModeType == UI_MODE_TYPE_TELEVISION` or `FEATURE_LEANBACK`; `val LocalTv = staticCompositionLocalOf { false }`.
4. `SettingsRepository`: when `settings.json` does not exist and `isTv(context)`, the defaults have `receiveInBackground = true`. The banner is a vector drawable with the ghost shape of `ic_launcher` and the name as paths.

**Do not touch**

- a separate TV app

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- each new file under 80 lines.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git revert` the commit of this slice.

## Slice 10 — TV form from phone to hub

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyDiscovery.kt, ui/hub/DeviceCard.kt` | edit | TXT `form`, `NearbyDevice.form`, `hubIcon` |
| `linux/src/mdns/tr_mdns_browse.c, tr_mdns_browse.h` | edit | `tr_mdns_found_t.form` |
| `linux/src/nearby/tr_nearby.h, tr_nearby_devices.c; create linux/src/nearby/tr_nearby_transfer.h` | edit | `tr_nearby_device_t.tv` |
| `linux/src/services/gd_services.c, web/hub/hub.js, web/i18n.js, web/i18n/*.json` | edit | `form`, `hub.tv` |
| `linux/tests/test_mdns_browse.c` | edit | `form` |

**Edit instructions**

1. Android announces `setAttribute("form","tv")` when `isTv(context)`; `announcedDevice` sets `NearbyDevice.form = "tv"` only for that exact value; `hubIcon` gives `Icons.Outlined.Tv` for it. The wire type stays `phone`.
2. Browse: `char form[3]` set to `tv` only when TXT `form=tv`.
3. Move the `tr_nearby_transfer_t` block of `tr_nearby.h` into `tr_nearby_transfer.h`, included from `tr_nearby.h`, then add `bool tv;` to `tr_nearby_device_t`; `tr_nearby_devices.c` copies it from the announcement (false for other routes unless already set for that id).
4. `add_devices` in `gd_services.c` passes `"tv"` or `""` to `add_device` as `form`; `hub.js` `about()` shows `t("hub.tv")` for `form === "tv"`; add `hub.tv` ("TV" and the eight locales) with `.blocks/i18n-add.py --after hub.phone`.
5. Test: a TXT with `form=tv` gives `tv`, `form=x` gives empty.

**Do not touch**

- the service open message (it has `form` already)

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `tr_nearby.h` under 500, `tr_nearby_devices.c` at most 500, `NearbyDiscovery.kt` at most 395.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git revert` the commit of this slice.

## Slice 11 — TV start screen

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/ui/tv/TvHome.kt, ui/tv/TvParts.kt` | create | `TvHome`, `TvCard`, `TvRow` |
| `android/app/src/main/java/com/ghostdesk/android/AppNav.kt, MainActivity.kt, ui/account/AccountScreen.kt` | edit | `LocalTv`, `TvHome`, "Later" |

**Edit instructions**

1. `MainActivity.setContent` provides `LocalTv`. `AppNav` shows `TvHome(groups, actionsFor, cast shown, onOpenWalkie, onOpenShares, onOpenChats, onOpenSettings)` instead of `HubScreen` when `LocalTv.current`; dialogs stay.
2. `TvHome`: 5 % margin; left column ghost (SLEEP after 60 s without a key, else CALM), time, "Ready for casting as <phoneName>"; right rows "My devices", "Friends", "On this TV" (Walkie-talkie, Folders, Chat, Settings). Body text at least 18 sp, titles 32 sp.
3. `TvCard` 220x140 dp; focused: 3 dp edge in the action colour and scale 1.06 over 150 ms, none when animations are off. First card focused at start (`FocusRequester`), focus returns to the card left (`rememberSaveable` key). OK opens the actions of the item as a list at the right side, focus on the first, Back closes. Without the entries Paste, Bluetooth controller and camera or microphone features the device lacks.
4. Hidden on a TV: share dialog entry points, "Receive in the background" switch (slice 12 hides it in settings).
5. `AccountScreen` on a TV: "Later" first and focused, with "Typing with a remote is slow. A phone with the GhostDesk remote can type it."

**Do not touch**

- `HubScreen.kt`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `TvHome.kt` about 290, `TvParts.kt` about 200, `AppNav.kt` at most 470.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git revert` the commit of this slice.

## Slice 12 — Remote focus: chat, settings, walkie

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/theme/Focus.kt` | create | `tvFocus`, `tvPadding` |
| `android/app/src/main/java/com/ghostdesk/android/ui/chat/ChatScreen.kt, ui/settings/SettingsSheet.kt, ui/nearby/PromptDialog.kt, ui/walkie/WalkieScreen.kt, ui/folders/FolderScreen.kt` | edit | focus |

**Edit instructions**

1. `Modifier.tvFocus()`: on a TV an action-coloured 3 dp edge while focused; no change elsewhere. `Modifier.tvPadding()`: 5 % overscan margin on a TV.
2. Apply `tvFocus()` to every tappable element of the listed screens; keep the visual order; no focus trap; Back leads one step out; chat text at least 18 sp on a TV.
3. `SettingsSheet` is a full screen on a TV, without "Receive in the background", Bluetooth controller and clipboard switches.
4. `PromptDialog`: the "Refuse" button gets the focus first.
5. Walkie: holding OK (`Key.DirectionCenter`, `Enter`) on the talk button talks on key down and stops on key up; without a microphone the screen says "This TV can only listen." and has no talk button.

**Do not touch**

- protocol code

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- all at most 500; if `WalkieScreen.kt` passes 480 move the key handling to `ui/walkie/WalkieTvKeys.kt`.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git revert` the commit of this slice.

## Slice 13 — Remote keys and wide layout

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/ui/remote/RemoteScreen.kt, ui/cast/PlayerActivity.kt, ui/viewer/ViewerActivity.kt, ui/chat/ChatListScreen.kt, ui/folders/FolderScreen.kt` | edit | keys, two columns |
| `android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerTvKeys.kt` | create | `ViewerTvKeys` |

**Edit instructions**

1. `RemoteScreen` on a TV: arrows, OK, Back-held and media keys go to the target as `RemoteAction` down and up; a short Back leaves the screen.
2. `ViewerTvKeys` (used from `ViewerActivity.dispatchKeyEvent` only on a TV): arrows move the pointer with speed rising from 6 to 30 px per tick while held, OK clicks, Play/Pause opens the menu; physical mouse, keyboard and controller events pass through unchanged.
3. `PlayerActivity`: controls are focusable; media rewind and fast-forward seek 10 s; keys show the controls for 3 s.
4. From 840 dp width chat and folders show list and content side by side (`BoxWithConstraints`), else as today.

**Do not touch**

- `web/**`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `ViewerActivity.kt` at most 460, `ViewerTvKeys.kt` about 100, `FolderScreen.kt` at most 500 (two-column part in `ui/folders/FolderWide.kt` if it would pass).

**Context Sync and rollback**

- Sync: none.
- Rollback: `git revert` the commit of this slice.

## Slice 14 — Linux shares cast to asker

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_share_serve.c` | edit | request `play` in `gd_share_from_visitor`, `serve` |
| `linux/src/services/gd_share_page.c` | edit | `remove_share` and `add_or_edit` end the cast |
| `linux/src/services/gd_cast.c, gd_cast.h, gd_cast_internal.h, gd_cast_page.c, gd_cast_source.c, gd_cast_source.h` | edit | `gd_cast_play_fd`, `gd_cast_end_shared`, `gd_cast_source_open_fd` |
| `linux/src/services/gd_services.c, gd_services.h` | edit | `gd_services_cast` |
| `linux/tests/test_share.c` | edit | `play` |

**Edit instructions**

1. `gd_cast_source_open_fd(cache, fd, name)`: as `open_file` but on a descriptor it takes over; type from `name`.
2. `int gd_cast_play_fd(gd_cast_t *c, const char *device, int fd, const char *name)`: 0 started, 1 busy (phase opening or casting), else -1; it owns `fd` in every case. Store `int what_fd` (-1 when none) and `bool shared`; `open_cast` uses the descriptor instead of the path; title is `name`; playlists are refused from a share. `void gd_cast_end_shared(gd_cast_t *c)` ends the cast when `shared`.
3. `gd_cast_t *gd_services_cast(gd_services_t *s)` returns `s->cast`.
4. Share: accept `t == "play"`; it needs the same permission as `get` (`permitted(f,l,share,"get",false)`), refuses over Bluetooth with `slow`, opens through `gd_share_open_root` and `gd_share_get` only, then `gd_cast_play_fd` for the channel's peer id; reply `ok` with the file name, or `no` with `busy`, `permission`, `missing` or `name`. Both `gd_cast_*` and `gd_services_cast` are `#pragma weak` here; absent means `missing`.
5. After a share is removed or edited, call `gd_cast_end_shared` when the lock of the folder service is not held.
6. Test: `play` of a file outside the share is refused; without the cast service the answer is `missing`.

**Do not touch**

- `gd_share_fs.c` (the only way to open a share's file)

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- all files at most 500.

**Context Sync and rollback**

- Sync: `icm/docs/nearby-services.md` C7: add the `play` line.
- Rollback: `git revert` the commit of this slice.

## Slice 15 — Android folders play on TV

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/folders/FolderHost.kt, FolderVisit.kt, ui/folders/FolderScreen.kt` | edit | `play` |
| `android/app/src/main/java/com/ghostdesk/android/cast/CastService.kt, CastSource.kt, CastHub.kt, nearby/NearbyHub.kt` | edit | share-originated cast |
| `android/app/src/test/java/com/ghostdesk/android/FolderTest.kt` | edit | `play` |

**Edit instructions**

1. `FolderHost.asked` accepts `"play"`: same permission as `get`, `slow` over Bluetooth, the file opened only through `ShareFiles.get`; then `cast.playShared(peer, stream, size, name)` (new: returns false when a cast runs, answer `busy`); success answers `ok` with `name`. The stream is spooled to the cast cache unless it is a seekable file. A removed, narrowed or unticked share calls `cast.endShared()`.
2. `FolderHost` gets the two cast functions as constructor parameters with defaults that answer `missing`,. Move the construction of `FolderHost` out of `NearbyHub.kt` into a function `createFolderHost` in `cast/CastHub.kt`, which wires them, so that `NearbyHub.kt` stays at most 500 lines.
3. `FolderVisit.play(share, path)`: `cast.expect(device)`, send `play`; `ok` needs nothing more; `no` shows its sentence; no answer in 10 s shows "Update GhostDesk on <name>."
4. `FolderScreen` on a TV: a media file (by extension mp4, mkv, webm, mov, mp3, m4a, ogg, flac, wav, jpg, jpeg, png, webp, gif) offers "Play" first.

**Do not touch**

- the other folder requests

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:compileDebugUnitTestKotlin)
python3 -I icm/_tools/check_caps.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `FolderHost.kt` at most 430, `FolderVisit.kt` at most 490, `NearbyHub.kt` at most 500.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git revert` the commit of this slice.

## Slice 16 — Docs, site, catalog, contexts

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `icm/docs/features.md, site-coverage.json, nearby-services.md, history.md, roadmap-todos.md, cast-and-tv-plan.md` | edit | 2.2.0 |
| `site/index.html, site/features.html` | edit | `#next` |
| `android/CONTEXT.md, linux/CONTEXT.md, web/CONTEXT.md, tests/CONTEXT.md, icm/_rules/11-stack-adapters.md` | edit | new modules |

**Edit instructions**

1. Catalog entries with all six fields (status `beta`, not run on devices): casting from the hub, casting from Android, Android player, Android TV, TV remote navigation, folder playing on TV; one coverage entry each.
2. `site/index.html`: add these to "Coming in the next release" (`#next`), keeping 2.1.0 items and `data-after`; do not change the published version. `features.html` gets the same features.
3. Protocol page: C7 `play`, C9 note that Android is a source and receiver, `form` in discovery TXT. Stack adapters: Casting row (Android), Media3 1.8.0, `armeabi-v7a`.
4. Contexts name the new files and say which parts never ran on a device. History gets one line; roadmap says 2.2.0 built, not released; the plan page status says "Built as 2.2.0" with its boxes ticked.

**Do not touch**

- source files

**Verification**

```bash
node --experimental-default-type=module --test tests/site.test.mjs tests/version.test.mjs tests/i18n.test.mjs
python3 -I icm/_tools/links.py
python3 -I icm/_tools/check_caps.py
python3 -I icm/_tools/check_icm.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- every `CONTEXT.md` under 80 lines, `features.md` at most 500 (the cap covers no `.md`, keep it readable).

**Context Sync and rollback**

- Sync: this slice is the sync.
- Rollback: `git revert` the commit of this slice.

## Slice 17 — Test everything and fix failures

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `any source or test file` | edit only to fix a failing command or a security finding | recorded in `changes.md` |

**Edit instructions**

1. Run the commands below in order. For each failure fix the root cause (never delete or weaken a test), rerun it, and record the file and reason in `changes.md`. Includes the tests 2.1.0 deferred: `test_bt_services`, `test_hotspot`, `test_link`, Android `BtServicesTest` and `LinkTest`.
2. If `unshare` is refused, run `ctest -R "^test_mdns$"` directly and say so. A command that cannot run on this computer is recorded with its error, not skipped silently.
3. Run the live health check only against a test host started from `linux/build-headless` on a free port; never touch the installed service.
4. Security review by reading: Bluetooth listener (`tr_ble*`, `NearbyBle.kt`), `link` (`gd_link*.c`, `LinkService.kt`), both cast servers, both address checks, folder `play`. Fix what is exploitable; list the rest with severity in `changes.md`.
5. Append to `changes.md` the real-device checklist: the one of `icm/docs/no-network-plan.md` slice N9, plus cast computer to phone, phone to computer, friend question, background start, TV install, every screen with a remote, folder play on TV.

**Do not touch**

- behaviour not needed for a fix; `.github/**`; no push

**Verification**

```bash
node --experimental-default-type=module --test tests/*.test.mjs
python3 tests/web_smoke.py
cmake -S tailrtc -B tailrtc/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DTAILRTC_CRYPTO_BACKEND=openssl && cmake --build tailrtc/build && ctest --test-dir tailrtc/build --output-on-failure -j9
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'
unshare -rn sh -c 'ip link set lo up; ip link set lo multicast on; ip route add 224.0.0.0/4 dev lo; ctest --test-dir linux/build-full -R "^test_mdns$" --output-on-failure'
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
./scripts/build-local-deb.sh
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug :app:lintDebug :app:minifyReleaseWithR8)
python3 -I icm/_tools/links.py
python3 -I icm/_tools/check_caps.py
python3 -I icm/_tools/check_icm.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- splits needed by a fix keep files at most 500.

**Context Sync and rollback**

- Sync: contexts and docs that a fix makes wrong.
- Rollback: `git revert` the commit of this slice.

## Final gated step (irreversible)

- [ ] After `04-verify` passes: push `main` (authorised by the owner's instruction of 2026-12-26, even though nothing was
  tried on devices), then watch CI and Pages until green. No tag, no release, no host update.

## Risks

- Nothing of 2.0.0 to 2.2.0 has run on real devices; player, TV focus and the direct network are the weakest.
- The cast servers are new listeners: token, address and request limits are the protection; plain HTTP on the LAN.
- Media3 1.8.0 must be downloadable by Gradle; if it is not, the executor takes the newest version it can fetch and records it.
- Sizes are estimates; a file that would pass 500 lines is split in the same folder.
