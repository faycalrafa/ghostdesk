# Changes — 2.3.0 UI/UX transformation

## Slice 1 — Version 2.3.0, picture block, slow-phone tests

- Files: `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts`, `.blocks/{phone-shots.py,android-shots.py,INDEX.md}`,
  `NearbyPairingPeers.kt`, `NearbyOwnerTest.kt`, `NearbyAutoTest.kt`, `NearbyHubDeviceTest.kt`.
- Tests: `threeDevices` and `theLatestDecisionCounts` failed on the phone; both pass on a slow emulator now.
- Deviation: accounts were already kept in a `ConcurrentHashMap`, so that was not why `threeDevices` failed. Its clock jumped
  1 s every 50 ms, also while devices paired, so a 10 s limit ran out in half a second. The clock now jumps only while nobody
  pairs (`NearbyAutoTest.kt`, not listed). `getOrPut` became `computeIfAbsent`, which derives once also for two threads.
- Deviation: `android-shots` got `--steps` (runs `phone-shots` on its own emulator, to try the block without a phone) and
  `--pictures` (which tests run again at font scale 1.5). `phone-shots` also lists steps it could not read in `unread`:
  Android refuses to describe a screen that never rests, such as one with the moving ghost.

## Slice 2 — Shared gamepad page

- Files: `web/pad/{index.html,pad.js,pad.css}`, `web/gamepad-logic.js`, `web/gamepad.js`, `web/index.html`, `web/i18n.js`,
  `web/i18n/*.json`, `tests/pad.test.mjs`, `scripts/minify-web.py`, `.blocks/{hub-shots.py,INDEX.md}`.
- Tests: `tests/pad.test.mjs` (8). Pictures of all presets, the menu, the editor and a real controller at 800x360, 640x320,
  1180x760 and 360x740 with `hub-shots --page /pad/index.html`: no page error, no overflow.
- `mountPad({ layer, bar, bridge, preset })` returns `{ setPhysical, back }`; the phone page puts them on `window` as
  `padPhysical` and `padBack`. `preset` is used until one was chosen on the page. `bridge.preset(name)` is also called once at
  the start, which tells the app that the page is ready. The page mounts itself only with `data-pad` on `<html>`.
- Deviation: only stick movement waits for the 8 ms; a button or trigger goes at once, as in the viewer, or a short tap could vanish.
- Deviation: `pad.js` is 340 lines instead of about 220 (menu with keys, Guide, labels); the cap is 500.
- Deviation: `minify-web.py` leaves `pad/` out of the host's bundle. Bundling removes the modules it imports, and only the apps show it.

## Slice 3 — Gamepad page in the app

- Files: `android/app/build.gradle.kts`, `android/app/proguard-rules.pro`, `ui/remote/{GamepadPane,PadPage,PhysicalPad}.kt`,
  `ui/remote/GamepadParts.kt` (deleted), `remote/GamepadState.kt`, `data/Models.kt`, `GamepadStateTest.kt`, `PadPageTest.kt`,
  `androidTest/{RemoteScreensTest,Screens}.kt`, `.blocks/android-shots.py`.
- Tests: `PadPageTest` (6). `RemoteScreensTest.gamepad` drives the real page in a WebView: A, Generic with Space, the editor, Back, Close.
- Deviation: a real controller while Generic is chosen goes as an Xbox controller (`virtualPad`). Without this it would do nothing
  while the page says that it is used. Without a real one Generic makes no controller, as planned.
- Deviation: `proguard-rules.pro` keeps the bridge's methods, or the release build would lose them. `padAssets` also takes
  `i18n/hub/`, because `i18n.js` loads both files of a language.
- The page gets a strict content policy; every request is answered from the assets or with 404. `preset()` is its sign of life for the 5 s limit.
- Seen once: the very first emulator run ended with `Process crashed`, no log was kept. It did not happen again in 7 runs; the block
  now keeps `logcat.log` when a run fails. To be watched on the phone in slice 23.

## Slice 4 — Compact remote screen

- Files: `ui/remote/{RemoteScreen,RemoteBar,RemoteTv,RemotePad,HoldKey}.kt`, `androidTest/{RemoteScreensTest,Screens}.kt`.
- Tests: `RemoteScreensTest.remote`: every key whole and at least 48 dp at font scale 1.0 and 1.5, within 640 dp, and on its side; the
  content starts within 112 dp of the status bar (104 dp).
- `HoldKey` (new) is the pressed-while-held key of the remote, the mouse buttons and the key rows, with a press state.
- Deviation: only the note that matters most is shown, one at a time. A trackpad or gamepad that the other device does not have
  is a state of its own in the page instead of a note over an empty page; the uinput command stands there, as only the gamepad needs it.
- Deviation: on its side the ring stands beside the keys, or the page would need scrolling again.
- `Controls` and `RemoteTopBar` are `internal`, so that the screen tests can show them without a device.

## Slice 5 — Keyboard with trackpad and keys

- Files: `ui/remote/{TypingPane,KeyRows,TrackpadPane,RemoteScreen}.kt`, `remote/StickyKeys.kt`, `StickyKeysTest.kt`,
  `androidTest/{RemoteScreensTest,Screens}.kt`, `.blocks/android-shots.py` (shows the phone's keyboard on the emulator).
- Tests: `StickyKeysTest` (6). `RemoteScreensTest.keyboard`: Ctrl+Alt+C typed on the phone's keyboard, a locked Alt, text again, F2, `Fn`,
  sizes, and on its side with and without the phone's keyboard, at font scale 1.0 and 1.5.
- Deviation: F1 to F12 go when tapped, not while held, where their row scrolls; a swipe would press them otherwise.
- Deviation: Enter, Space and capitals also become keys with a modifier held (Alt+Enter, Ctrl+Space, Ctrl+Shift+C).
- Deviation: on a screen lower than 720 dp the row of modes gives way while the phone's keyboard is up, below 480 dp the top bar too
  (`crowded`). Without it 140 dp of trackpad do not fit at 640 dp. On its side the phone's keyboard waits for its button.
- Deviation: key labels grow to 1.15 times at most, because a key has a fixed width; the full names are read aloud.
- Open: `PrtSc` does nothing over Bluetooth, and Generic's Shift and Ctrl neither: `HidKeymap.kt` has no codes for them and was not to be touched.
- Open: Super cannot be sent by itself, only with another key.

## Slice 6 — Bottom bar and Devices page

- Files: `AppNav.kt`, `AppDialogs.kt`, `AppRoutes.kt`, `ui/shell/MainShell.kt`, `ui/hub/{HubScreen,HubParts,LargeDeviceCard,DeviceCard}.kt`,
  `ui/chat/ChatListScreen.kt`, `ui/folders/SharesScreen.kt`, `ui/walkie/WalkieParts.kt`, `RouteTest.kt`, `androidTest/{MainScreensTest,Screens,RemoteScreensTest,AccountScreensTest}.kt`,
  `.blocks/android-shots.py`.
- Tests: `RouteTest` (5). `MainScreensTest.devices` with 0, 1 and 5 devices, dark and light, at 360x640 dp and font scale 1.0 and 1.5.
- Deviation: `Add by link` is a "+" in the top bar, as requirement 1 says, not an entry of the overflow.
- Deviation: the large card is a file of its own. A phone's card has `Send` in the place of `Control`.
- Deviation: own devices and friends show no code on their card any more: they have proved who they are. Strangers keep it.
- Deviation: only a pull shows the sign of a refresh, because the app also looks by itself. TalkBack gets `Refresh` as an action of the list.
- Deviation: the chat list has rows like the other lists: initial, name, last line, count.
- `WalkieEntry` is gone one slice early; its scan loop is `WalkieScan` in `WalkieParts.kt` until slice 7 moves it.
- `android-shots` got `--height` (1280 is 640 dp) and `--keep` (the next run uses the same emulator).

## Slice 7 — Walkie-talkie behind the left handle

- Files: `ui/shell/SidePages.kt`, `ui/walkie/{WalkieScan,WalkieParts,WalkieScreen}.kt`, `ui/hub/HubScreen.kt`, `AppNav.kt`,
  `androidTest/{MainScreensTest,Screens}.kt`.
- Tests: `MainScreensTest.walkiePage`: the handle, Back, a swipe both ways, no swipe while the talk key is held, none from Folders.
- Deviation: `SidePages` hands the handle to the page, which places it at the edge of its content; on a wide screen it would lie on the
  rail otherwise. The pager lies around the bar, so the walkie-talkie covers it.
- Deviation: the handle is `primaryContainer` with an `outline` edge, one step lighter than planned, or it vanishes on a card. It
  widens by 8 dp while pressed.
- A pull of 30 % of the width turns the page, instead of the half that Compose asks for.
- For slice 23, by hand with gesture navigation: the edge above and below the handle is Back, and a finger that moves on the held talk key turns no page.

## Slice 8 — Walkie-talkie screen and invitations

- Files: `ui/walkie/{WalkieScreen,WalkieChannelView,WalkieLobby,InviteSheet,WalkieOptions,WalkieParts}.kt`, `ui/shell/AppSheet.kt` (new),
  `ui/hub/{StrangerSheet,DeviceCard}.kt`, `InviteRowsTest.kt`, `androidTest/{WalkieScreensTest,Screens,RemoteScreensTest}.kt`.
- Tests: `InviteRowsTest` (6). `WalkieScreensTest` (3) at 360x640 dp and font scale 1.0 and 1.5: `Invite`, `Leave` and the talk key are whole
  and above each other; the lobby, the dialog with the phone's keyboard up, the sheets, and the screen on its side.
- Deviation: the state, the line below it and the voice stand in one display, whose height does not change, so the talk key never moves.
- Deviation: on a wide screen (television, phone on its side) the talk key stands beside the rest. In large type the left half scrolls there,
  the buttons do not.
- Deviation: without a microphone the key says "Listen only". The empty lobby and the switched-off radio have a ghost and one button.
- `AppSheet` is the look of every bottom sheet from now on; the sheet of a stranger's computer uses it too.
- `Invited` is kept while the channel lasts, also when the sheet is closed in between.

## Slice 9 — Folders page

- Files: `ui/folders/{FoldersTab,ShareSheet,SharesScreen,FolderParts}.kt`, `folders/SharePath.kt`, `ui/shell/PageParts.kt` (new), `ui/chat/ChatListScreen.kt`,
  `ui/settings/SettingsSheet.kt`, `AppNav.kt`, `AppDialogs.kt`, `SharePathTest.kt`, `androidTest/{MainScreensTest,Screens}.kt`.
- Tests: `SharePathTest` (4). `MainScreensTest.folders`: both parts, a tap on a share, an offline device that does nothing, the empty page, the sheet.
- `PageParts` has what every page shares: `PageBar`, `PageRow`, `IconTile`, `RowLine` and `Segments`. The chats use the bar too.
- Deviation: `Segments` in place of Material's segmented button, whose halves get different heights in large type.
- Deviation: `readablePath` also gets the authority and the name, as the id alone does not say whose folder it is. `home:` is Documents.
- Deviation: the sheet asks first who can see the folder and then what they may do, because without the first the second means nothing.
- With no share the page has one ghost and one button. `Stop sharing` says that the files stay.

## Slice 10 — Settings pages

- Files: `ui/settings/{SettingsTab,SettingsPages,UpdatePage,SettingRow,RemoteSettings}.kt`, `ui/settings/SettingsSheet.kt` (deleted), `AppNav.kt`, `AppRoutes.kt`,
  `AppDialogs.kt`, `ui/hub/HubParts.kt`, `ui/account/AccountScreen.kt`, `ui/nearby/PairedDevices.kt`, `RouteTest.kt`, `androidTest/MainScreensTest.kt`.
- Tests: `RouteTest` knows the seven pages. `MainScreensTest.settings` opens every page; `theApp` walks through the real app by its tabs, a page and Back.
- Deviation: `RemotePage` stays in `RemoteSettings.kt` beside the check of the service, which the list needs too (`rememberRemoteOn`).
- Deviation: on a television the list has Back in its bar, as there is no bar with tabs.
- What belongs together stands in one card (`SettingsCard`); the pages are at most 640 dp wide. `Copy` is only an icon in large type, or the code would break.
- The remote page already names `View screen`, which comes with slices 14 and 15.

## Slice 11 — Device sheet, sound and cast

- Files: `ui/hub/{DeviceSheet,DeviceCard,LargeDeviceCard}.kt`, `ui/av/AvScreen.kt`, `ui/cast/CastScreen.kt`, `AppNav.kt`, `AndroidManifest.xml`, `DeviceSheetTest.kt`,
  `androidTest/MainScreensTest.kt`.
- Tests: `DeviceSheetTest` (5). `MainScreensTest.deviceSheet` and `soundAndCast` at 360x640 dp and font scale 1.0 and 1.5.
- Deviation: `Edit` stands before `End friendship`, so that what takes something away comes last.
- Deviation: the running cast looks like a player (large play key, times under the bar); its commands are the same.
- Deviation: `windowSoftInputMode="adjustResize"` for `MainActivity`. In large type Android pushed the bar under the clock while a field was typed in.
- Open: on a phone only 640 dp wide on its side, a key of the keyboard page is 44 dp wide (`RemoteScreensTest.keyboard` with `--height 1280`; it passes with 1600).

## Slice 12 — Contract C10 and Linux picture

- Files: `icm/docs/nearby-services.md`, `linux/src/util/gd_png.{h,c}`, `linux/src/host/tr_host_still.{h,c}`, `linux/tests/test_{png,host_still}.c`,
  `linux/CMakeLists.txt`, `linux/packaging/deb/build-deb.sh`.
- Deviation: `test_host_still` is added (capture, portal, lock and screen power faked), or the refusals had no test.
- Deviation: screen off is read from `/sys/class/drm/*/dpms` first; GhostDesk's own state only knows what it did itself, and a capture wakes a sleeping screen.
- Deviation: on a portal desktop the session is opened as for a viewer and stays open, because it is shared. A lock that starts meanwhile refuses the picture too.
- Limits: a saved permission that the desktop no longer accepts can make a window appear on that computer (the present retry of `src/capture/`). Without
  `org.freedesktop.ScreenSaver` the lock is not known, and the picture shows the lock screen.

## Slice 13 — Linux service `screen`

- Files: `linux/src/services/gd_screen{.h,.c,_page.c,_internal.h}`, `gd_services.{h,c}`, `linux/src/host/tr_host_{nearby,hub}.c`,
  `linux/tests/test_{screen,host_hub,host_nearby}.c`, `linux/CMakeLists.txt`.
- Parts are at most 262 143 bytes (the contract), the last at most 16 KiB, because a closing channel has 500 ms for what is still queued.
- The asker shows `ready` once the channel has ended. `ended` before all bytes, a second `image`, data before it, data after the end and an empty part are `invalid`.
- The notice is shown when any part was sent. A friend appears under the name it was accepted with. At most 4 devices at a time.
- A 2.2 computer answers `unavailable` to a service it does not know, so that sentence also has to name an update.
- Before slice 21: `wish()` in `tr_nearby_notify_access.c`, the hub page and the desktop app say "<name> wants a picture of this screen".

## Slice 16 — Desktop app shell and host bridge

- Files: `desktop/{package.json,bun.lock,tsconfig.json,build.ts}`, `desktop/src/{main,preload,shared,ui}/`, `desktop/test/`, `.blocks/desktop-start.py`,
  `icm/_rules/11-stack-adapters.md`. Electron 45.8.2, React 19.3.1, TypeScript 7.1.2.
- Deviation: Electron 45 does not download its runtime when installed; `bun node_modules/electron/install.js` does.
- Deviation: the address of an allowed request to control carries the permission, so the main process opens it and takes it out of the state. A web address in a
  message is opened by message id and number.
- Deviation: no second notice for requests, the host shows one; the task bar entry asks for attention. Every permission of the page is refused, mouse capture too.

## Slice 17 — Design parts, devices and requests

- Files: `desktop/src/ui/{theme,parts,shell,devices,requests}/`, `ui/{i18n,web,act,nav,drop,format}.ts`, `.blocks/{desktop-shots,i18n-add}.py`.
- Deviation: the words `desk.*` are in `desktop/src/ui/words/`, not in `web/i18n/`, which would pass 500 lines. `tokens.css` and the ghost come straight from `web/`.
- Deviation: the rail is 80 px, or "Einstellungen" does not fit; buttons are 36 px to look at and 44 px to hit.

## Slice 18 — Control, remote and `View screen`

- Files: `desktop/src/ui/{remote,screen}/`, `desktop/test/{keys,picture}.test.tsx`.
- Deviation: losing the focus lets everything go but keeps the channel; hiding the window ends it. "Use this keyboard" sends the arrow keys and Escape.
- Open: at 420x640 the upright gamepad lets a stick and X overlap a little; `Edit layout` moves them.

## Slice 19 — Chat, folders, sound and cast

- Files: `desktop/src/ui/{chat,folders,av,cast}/`, `ui/shell/Shell.tsx`, `ui/parts/Menu.tsx`, three tests.
- Every call of the hub page has its place in the window. Deviation: `folder/pick` and `cast/pick` are replaced by the app's own dialogs, so zenity or kdialog is not needed.

## Slice 20 — Walkie-talkie and settings

- Files: `desktop/src/ui/{walkie,settings}/`, `src/main/{autostart,leaving}.ts`, three tests.
- Every action of the Cairo panel has its place, but for these:

| Panel | In the window |
|---|---|
| wake a computer, drop files on one | in the list; on the page of the device |
| "Open an AI helper in a terminal" | not taken over; the click only opened the problem details |
| Tailscale computers without nearby sharing | **missing**: the host's API does not list them. The panel can go once it does |

- Deviation: the window keeps its own dark look, with amber for speaking. A closed or crashed window ends the remote, the talk and the picture it began.
- Deviation: the details for a problem report leave out the code and the addresses.

## Slice 21 — Desktop package and start

- Files: those of the plan, `linux/src/cli_desktop.h`, `.blocks/desktop-{deb,start}.py`, `desktop/package.json`, `tests/version.test.mjs`, `install.sh`,
  `scripts/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`.
- The package diverts the `ghostdesk.desktop` of `ghostdesk`, because the desktop portal knows the host by that name. `ghostdesk panel` keeps the Cairo panel for root.
- `install.sh` installs `ghostdesk-desktop` again when it was there. `build-local-deb.sh` skips the package without Bun.
- For the security review: Electron's fuses are as delivered, so `ELECTRON_RUN_AS_NODE` and `--inspect` work for programs of the same user.

## Slice 14 — Android service `screen`

- Files: `screen/{ScreenService,ScreenWire,ScreenSource,ScreenHub}.kt`, `remote/RemoteAccessibilityService.kt`, `nearby/{NearbyHub,NearbyLook,LinkHub,NearbyNotifications}.kt`,
  `ui/nearby/PromptDialog.kt`, `ui/settings/RemoteSettings.kt`, `ui/remote/PadPage.kt`, `res/xml/remote_accessibility.xml`, `res/values/strings.xml`,
  `ScreenServiceTest.kt`, `androidTest/ScreenPictureTest.kt`.
- Tests: `ScreenServiceTest` (10) with two devices over real connections. `ScreenPictureTest` on an emulator: a real picture, a second one at once, GhostDesk in
  front, a dark screen, and the question.
- Trust is checked at `judge`, at open, and again before each try; the channel itself ends within 250 ms when it is gone. The picture is wiped after sending.
- Deviation: a friend's picture waits up to 10 s for the owner to leave GhostDesk. "Allow" is pressed in GhostDesk or its notification, so without this a friend
  would always get `unavailable`. The question says so. The guard is looked at before and after the picture; one taken while GhostDesk came up is thrown away.
- Deviation: the notice has a channel of its own without a pop-up, or it would be in the next picture. One stays for each device; it sounds each time.
- Deviation: parts and the end as on Linux: at most 262 143 bytes, the last at most 16 KiB, `bye` only when nothing waits any more.
- Deviation: `clear()` also does what `cancel()` was planned for. `offline` is a reason of the phone itself, `limit` too.
- `link` stays while a picture is on its way. `lintDebug` ran for the first time: a false alarm about `PadBridge` is silenced in `PadPage.kt`.
- For the security review: Android leaves protected windows (`FLAG_SECURE`) black. A phone that forbids GhostDesk notifications tells its owner nothing.

## Slice 15 — Android picture screen

- Files: `ui/screen/{PictureScreen,PictureWords,PictureZoom,ZoomPicture}.kt`, `screen/PictureFiles.kt`, `AppNav.kt`, `AppRoutes.kt`, `ui/tv/TvHome.kt`, `res/xml/file_paths.xml`,
  `androidTest/{ScreenPictureTest,MainScreensTest,Screens}.kt`, `PictureWordsTest.kt`.
- Tests: `PictureWordsTest` (3); `ScreenPictureTest` (4) and `MainScreensTest` (7) on an emulator at 360x640 dp and font scale 1.0 and 1.5, pictures looked at.
- Deviation: `offline` and `large` (over 64 megapixels) have sentences too. `unavailable` also names an update, as a 2.2 device does not know the service.
- The agents of slices 11 and 15 stalled near the end; their work was reviewed and finished in the main session.

## Slice 22 — Viewer dock, words, docs and site

- Files: `.blocks/web-shots.py`, `icm/docs/{features,history,roadmap-todos}.md`, `icm/docs/site-coverage.json`, `site/{index,features}.html`, `AGENTS.md`,
  `android/CONTEXT.md`, `linux/CONTEXT.md`, `web/CONTEXT.md`, `desktop/CONTEXT.md` (new).
- F12 was a fault of the block, not of the viewer: it opened the dock and left the tab of the collapsed one visible. The block hides it now; the pill and the dock stand apart on the phone.
- Deviation: the site has no new pictures yet; it had none of the apps before.

## Slice 23 — Full tests, device pass, security review

- `test_screen` aborted once with other suites and a build running: its loop asks again every 10 ms, and ended channels still held the 6 places of a device. The test waits for a place now; the limit and the service are unchanged.
- `build-deb.sh` refuses a program whose version is not the package's: the first local package said 2.2.0, because the build folder had kept an older `GHOSTDESK_VERSION`.
- On the owner's Pixel 5 (Android 14), updated in place: tabs, handle and swipe to the walkie-talkie, device sheet, remote (connected), keyboard, gamepad, and `View screen` of this computer at full size with zoom. No crash.
- On this computer (KDE neon, Wayland): `ghostdesk` and `ghostdesk-desktop` 2.3.0 installed; the desktop app starts sandboxed against the real host.
