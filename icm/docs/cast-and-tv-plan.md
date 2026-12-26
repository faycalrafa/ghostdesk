# Casting and Android TV — plan for 2.2.0

Status: Built as 2.2.0 (not released, tests not run yet). Originally deferred by the owner on 2026-12-26. It runs after 2.1.0 ([`no-network-plan.md`](no-network-plan.md), built).
Taken unchanged from the plan of 2.0.0, where these were slices 39 to 43. "Slice 37" and "slice 38" are the finished
cast slices of that run, and C1 to C9 are in [`nearby-services.md`](nearby-services.md). Read the named files again
before starting: 2.0.0 and 2.1.0 change some of them.

- [x] T1 — Cast page in the hub
- [x] T2 — Cast source on Android
- [x] T3 — Cast control and player on Android
- [x] T4 — Android TV start and layout
- [x] T5 — Every screen with a TV remote

## Slice T1 — Cast page in the hub

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `web/hub/cast.js` | create | `mountCast(root, api, device)` |
| `web/hub/cast-model.js` | create | `castState`, `timeText` |
| `web/hub/hub.js`, `web/hub/hub.css` | edit | tab, bar at the bottom while casting |
| `linux/src/services/gd_cast.c` | edit | action `pick` (file choice as in `gd_share.c`) |
| `web/i18n/*.json` | edit | `hub.cast.*` |
| `tests/hub-cast.test.mjs` | create | the model |

Read only: `linux/src/services/gd_cast.c`, `linux/tests/test_cast.c`; `web/hub/hub-api.js`, `web/tokens.css`.

**Edit instructions**

1. "Choose a file" or a field for a link; then devices as switches, up to 5, own ones and friends; "Cast". While casting: title, place, play/pause, seek, 10 s back and forward, each receiver with its state, "Stop".
2. Reasons as sentences: `drm` "This service protects its videos. They cannot be cast.", `format` "<name> cannot play this kind of file.", `off`, `full` "Five devices at most."

**Do not touch**

- playlists, queues

**Verification**

```bash
node --experimental-default-type=module --test tests/hub-cast.test.mjs tests/i18n.test.mjs
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `cast.js` ~230, `cast-model.js` ~90.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git checkout -- web/hub/hub.js web/hub/hub.css linux/src/services/gd_cast.c web/i18n/*.json`, then delete the created files.

## Slice T2 — Cast source on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/cast/CastCache.kt` | create | each part once |
| `android/app/src/main/java/com/ghostdesk/android/cast/CastSource.kt` | create | file and address |
| `android/app/src/main/java/com/ghostdesk/android/cast/CastHls.kt` | create | playlists |
| `android/app/src/main/java/com/ghostdesk/android/cast/CastServer.kt` | create | the temporary server |
| `android/app/build.gradle.kts` | edit | assets from `../../web/cast` |
| `android/app/src/test/java/com/ghostdesk/android/CastRelayTest.kt` | create | the cases of slice 37 |

Read only: `linux/src/services/gd_cast_*.c`, `linux/tests/test_cast_relay.c`.

**Edit instructions**

1. The same rules, limits, paths and checks as slice 37, without yt-dlp. A page link gives "This is a web page, not a video. Cast it from a computer with yt-dlp."
2. Files come as `content://` addresses with `openAssetFileDescriptor`; without random access the file is first copied into the cache folder, with progress. Online: `HttpURLConnection` with the address looked up and checked first and connected to exactly that address.
3. `CastServer`: plain `ServerSocket`, at most 24 threads, only `GET`, `HEAD` and `POST /state`, request head at most 8 KiB, 10 s to send it. Bound to the address of the network the receivers are in.
4. The page files come from the assets `index.html`, `cast.css`, `cast.js`, `hls.light.min.js`; `sourceSets["main"].assets.srcDir("../../web/cast")`.

**Do not touch**

- `web/cast/**` — used as it is

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.CastRelayTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `CastServer.kt` ~300, `CastCache.kt` ~210, `CastSource.kt` ~240, `CastHls.kt` ~170.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md` (`cast/`).
- Rollback: `git checkout -- android/app/build.gradle.kts`, then delete the created files.

## Slice T3 — Cast control and player on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/cast/CastService.kt` | create | handler for `cast`, both directions, clock |
| `android/app/src/main/java/com/ghostdesk/android/ui/cast/PlayerActivity.kt` | create | the player |
| `android/app/src/main/java/com/ghostdesk/android/ui/cast/CastScreen.kt` | create | choose and control |
| `android/app/src/main/java/com/ghostdesk/android/ui/cast/CastBar.kt` | create | small bar in the hub |
| `android/gradle/libs.versions.toml`, `android/app/build.gradle.kts` | edit | Media3 1.8.0: `exoplayer`, `exoplayer-hls`, `ui` |
| `android/app/src/main/AndroidManifest.xml` | edit | the activity, `VIEW` for `http(s)` video types, foreground type `mediaPlayback` |
| `android/app/src/main/java/com/ghostdesk/android/MainActivity.kt` | edit | shared links and videos offer "Cast" |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt`, `android/app/src/main/java/com/ghostdesk/android/AppRoutes.kt` | edit | menu "Cast", route |
| `android/app/src/test/java/com/ghostdesk/android/CastClockTest.kt` | create | the clock |

Read only: `icm/docs/nearby-services.md`; `linux/src/services/gd_cast.c`, `linux/tests/test_cast.c`.

**Edit instructions**

1. C9 with the clock of slice 38; both tests use the same numbers.
2. `PlayerActivity`: Media3 with the address built from the peer's own address, the port and the token. Pictures are shown fitted, sound with title and ghost `CASTING`. Full screen, screen on, controls for touch and for the keys of a remote (OK play/pause, left and right 10 s, back ends).
3. Starting from the background: allowed while the app is on screen or the accessibility service is on; else a notification "<name> casts <title>" with "Play". Own devices start without a question, friends are asked.
4. Sharing a video or a link to GhostDesk from another app offers "Send" and "Cast". Nothing starts without a tap on a device.
5. A format the device cannot decode ends with `format`. While casting, a foreground service keeps the phone serving, with "Stop" in its notification.

**Do not touch**

- Google Cast, DLNA

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.CastClockTest' --tests 'com.ghostdesk.android.CastRelayTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `CastService.kt` ~330, `PlayerActivity.kt` ~280, `CastScreen.kt` ~280, `CastBar.kt` ~100.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md`; `android/app/proguard-rules.pro` needs nothing for Media3.
- Rollback: `git checkout -- android/gradle/libs.versions.toml android/app/build.gradle.kts android/app/src/main/AndroidManifest.xml android/app/src/main/java/com/ghostdesk/android/MainActivity.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt android/app/src/main/java/com/ghostdesk/android/AppRoutes.kt`, then delete the created files.

## Slice T4 — Android TV start and layout

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/AndroidManifest.xml` | edit | `LEANBACK_LAUNCHER`, banner, features not required |
| `android/app/src/main/res/drawable/tv_banner.xml` | create | 320×180 with ghost and name |
| `android/app/build.gradle.kts` | edit | `abiFilters` with `armeabi-v7a` |
| `android/app/src/main/java/com/ghostdesk/android/tv/TvMode.kt` | create | `isTv(context)`, `LocalTv` |
| `android/app/src/main/java/com/ghostdesk/android/ui/tv/TvHome.kt` | create | start screen |
| `android/app/src/main/java/com/ghostdesk/android/ui/tv/TvParts.kt` | create | `TvCard`, `TvRow`, focus look |
| `android/app/src/main/java/com/ghostdesk/android/AppNav.kt` | edit | `TvHome` instead of `HubScreen` |
| `android/app/src/main/java/com/ghostdesk/android/data/SettingsRepository.kt` | edit | first start on a TV: `receiveInBackground = true` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyDiscovery.kt`, `linux/src/mdns/tr_mdns_browse.c`, `linux/src/mdns/tr_mdns_browse.h` | edit | optional TXT `form=tv` |
| `linux/tests/test_mdns_browse.c` | edit | `form` |

**Edit instructions**

1. Manifest: `android.software.leanback`, `android.hardware.touchscreen`, `camera`, `microphone`, `bluetooth` and `wifi` with `required="false"`; `android:banner`; `MainActivity` also gets the category `LEANBACK_LAUNCHER`.
2. `isTv`: `UiModeManager.currentModeType == UI_MODE_TYPE_TELEVISION` or `FEATURE_LEANBACK`. The device type on the wire stays `phone`, so that 1.10 understands it; `form=tv` is new and only changes icon and words.
3. `TvHome`: 5 % margin on all sides; on the left the ghost (`SLEEP` after 60 s without a key, else `CALM`), time and "Ready for casting as <name>"; on the right rows "My devices", "Friends", "On this TV" (Walkie-talkie, Folders, Chat, Settings). Text from 18 sp, titles 32 sp.
4. `TvCard`: 220×140 dp; focused: action-coloured 3 dp edge and size 1.06, 150 ms, none with reduced motion. The first card has the focus at start, and focus returns to the card that was left. OK opens the device's actions as a list from the right side.
5. Hidden on a TV: "Paste to clipboard", the share dialog, Bluetooth controller, "Receive in the background" (always on), everything that needs a camera or microphone that is not there.
6. First start: the account screen offers "Later" first, as typing with a remote is slow, and says that a phone with the GhostDesk remote can type it.

**Do not touch**

- a separate TV app or store listing

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.HubDevicesTest' --tests 'com.ghostdesk.android.NearbyTest' :app:assembleDebug)
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_mdns_browse)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `TvHome.kt` ~290, `TvParts.kt` ~200, `NearbyDiscovery.kt` ≤ 360, `tr_mdns_browse.c` ≤ 350.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md` (`tv/`), `icm/docs/nearby-services.md` C1 (`form`).
- Rollback: `git checkout -- android/app/src/main/AndroidManifest.xml android/app/build.gradle.kts android/app/src/main/java/com/ghostdesk/android/AppNav.kt android/app/src/main/java/com/ghostdesk/android/data/SettingsRepository.kt android/app/src/main/java/com/ghostdesk/android/nearby/NearbyDiscovery.kt linux/src/mdns/tr_mdns_browse.c linux/src/mdns/tr_mdns_browse.h linux/tests/test_mdns_browse.c`, then delete the created files.

## Slice T5 — Every screen with a TV remote

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/theme/Focus.kt` | create | `Modifier.tvFocus()`, `tvPadding()` |
| `android/app/src/main/java/com/ghostdesk/android/ui/chat/ChatScreen.kt` | edit | focus, large text |
| `android/app/src/main/java/com/ghostdesk/android/ui/walkie/WalkieScreen.kt` | edit | OK held is the talk key |
| `android/app/src/main/java/com/ghostdesk/android/ui/folders/FolderScreen.kt` | edit | list, "Play" for media |
| `android/app/src/main/java/com/ghostdesk/android/ui/cast/PlayerActivity.kt` | edit | controls by keys |
| `android/app/src/main/java/com/ghostdesk/android/ui/remote/RemoteScreen.kt` | edit | keys go on to the target |
| `android/app/src/main/java/com/ghostdesk/android/ui/nearby/PromptDialog.kt` | edit | focus on "Refuse" first |
| `android/app/src/main/java/com/ghostdesk/android/ui/settings/SettingsSheet.kt` | edit | full screen on a TV |
| `android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerActivity.kt` | edit | arrows move the pointer |

**Edit instructions**

1. Every element that can be tapped can be focused and shows it with `tvFocus()`; the order follows the picture; nothing traps the focus; Back always leads one step out.
2. Walkie-talkie: holding OK talks. Without a microphone the screen says "This TV can only listen."
3. Folders: videos, pictures and sound of a shared folder play on the TV with `PlayerActivity`, through a cast from the sharing device to this one. This uses the calls of slice T3 without changes.
4. Viewer: arrows move the pointer with growing speed, OK clicks, Play/Pause opens the menu; a mouse, keyboard or controller at the TV works as on a phone.
5. A width from 840 dp without a TV (tablets, unfolded phones) gets the two-column form of chat and folders, as the large layout exists now.

**Do not touch**

- `web/**`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.NearbyPromptTest' --tests 'com.ghostdesk.android.ChatTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- All files stay ≤ 500; `ViewerActivity.kt` is close to it: keys go into `ui/viewer/ViewerTvKeys.kt`.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/ui/chat/ChatScreen.kt android/app/src/main/java/com/ghostdesk/android/ui/walkie/WalkieScreen.kt android/app/src/main/java/com/ghostdesk/android/ui/folders/FolderScreen.kt android/app/src/main/java/com/ghostdesk/android/ui/cast/PlayerActivity.kt android/app/src/main/java/com/ghostdesk/android/ui/remote/RemoteScreen.kt android/app/src/main/java/com/ghostdesk/android/ui/nearby/PromptDialog.kt android/app/src/main/java/com/ghostdesk/android/ui/settings/SettingsSheet.kt android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerActivity.kt`, then delete the created files.
