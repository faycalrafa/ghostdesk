# Master plan — UI/UX transformation (2.3.0)

- Run slug: `ui-transformation` (the archive folder becomes `icm/_archive/runs/YYYY-MM-DD-ui-transformation/`)
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: approved 2026-12-26 by Faycal Rafa

## Goal

Rebuild the phone app's structure and its weakest screens, add `View screen` (a full-resolution picture of a device's
screen), and give the computer one new desktop app built with Electron, React, TypeScript and Bun. The C host and its
present protocols stay; the service `screen` is new.

## Inputs read

- `android/CONTEXT.md`, `linux/CONTEXT.md`, `web/CONTEXT.md`, `icm/docs/nearby-services.md`
- `icm/_rules/{02-auto-plan,05-security-and-secrets,07-file-size-and-boundaries,08-git-and-release,11-stack-adapters}.md`
- Android: `MainActivity`, `AppNav`, `AppRoutes`, `ui/hub/{HubScreen,DeviceCard}`, `ui/remote/*`, `ui/walkie/*`,
  `ui/folders/{SharesScreen,FolderParts}`, `ui/settings/SettingsSheet`, `remote/{RemoteWire,RemoteSender,RemoteTarget,GamepadState,RemoteAccessibilityService}`,
  `nearby/{NearbyHub,NearbyServices,NearbyChannel}`, `av/AvService`, `app/build.gradle.kts`
- Web: `gamepad{,-model,-view,-edit,-wire}.js`, `mobile-ui.js`, `hub/*`
- Linux: `host/{tr_host_hub,tr_host_nearby}.c`, `services/{gd_services,gd_remote,gd_av,gd_link}.*`, `nearby/tr_nearby_channel.h`,
  `capture/{tr_capture.h,tr_capture_internal.h}`, `panel/tr_panel_{actions,hub}.c`, `main.c`, `packaging/deb/build-deb.sh`

`A/` below stands for `android/app/src/main/java/com/ghostdesk/android/`, `AT/` for
`android/app/src/test/java/com/ghostdesk/android/`.

## Decisions

- **Gamepad:** the viewer's own modules run in a small local page inside the app, not a second drawing in Compose. That is
  the only way the two stay the same.
- **`View screen`** is a new service, `screen`, not a part of `remote`: looking and controlling are allowed separately.
- **Desktop app:** Electron runs on its own Node. Bun installs, bundles and tests. The window has no key and no Node; the
  main process calls the present local API with the local key, so the C host needs no new way in.
- **Cairo panel and `web/hub/` stay** in 2.3.0 as the fallback without the desktop package.
- **Size:** Electron adds roughly 100 MB to `ghostdesk-desktop` only. The host packages stay below 1 MB.

## Slice checklist

Executed top to bottom, one fresh subagent or session per slice (`icm/_rules/01-change-pipeline.md` §4).

Phone
- [x] Slice 1 — Version 2.3.0, picture block, slow-phone tests
- [x] Slice 2 — Shared gamepad page
- [x] Slice 3 — Gamepad page in the app
- [x] Slice 4 — Compact remote screen
- [x] Slice 5 — Keyboard with trackpad and keys
- [x] Slice 6 — Bottom bar and Devices page
- [x] Slice 7 — Walkie-talkie behind the left handle
- [x] Slice 8 — Walkie-talkie screen and invitations
- [x] Slice 9 — Folders page
- [x] Slice 10 — Settings pages
- [x] Slice 11 — Device sheet, sound and cast

`View screen`
- [ ] Slice 12 — Contract C10 and Linux picture
- [ ] Slice 13 — Linux service `screen`
- [ ] Slice 14 — Android service `screen`
- [ ] Slice 15 — Android picture screen

Computer
- [ ] Slice 16 — Desktop app shell and host bridge
- [ ] Slice 17 — Design parts, devices and requests
- [ ] Slice 18 — Control, remote and `View screen`
- [ ] Slice 19 — Chat, folders, sound and cast
- [ ] Slice 20 — Walkie-talkie and settings
- [ ] Slice 21 — Desktop package and start

Finish
- [ ] Slice 22 — Viewer dock, words, docs and site
- [ ] Slice 23 — Full tests, device pass, security review

## Rules for every slice

- Android build and tests: `(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug)`.
- Always also: `python3 -I icm/_tools/check_caps.py` and `python3 -I icm/_tools/links.py`, both exit 0.
- App text is English in the Kotlin source, as today. Web and desktop text goes through the i18n files.
- Every new control has a content description, a touch area of at least 48 dp (44 px on the computer) and `tvFocus()` where a
  television can reach it. Colours come from `MaterialTheme`, `LocalAppTokens` or `radioTokens`, never as literals.
- Rollback of any slice: `git revert <its commit>`. No slice changes stored data except by adding optional fields with defaults.
- Context Sync is collected in slice 22, unless a slice names a file.

## Slice 1 — Version 2.3.0, picture block, slow-phone tests

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts` | edit | version `2.3.0`; `versionCode = 17` |
| `.blocks/phone-shots.py`, `.blocks/INDEX.md` | create / edit | new block `phone-shots` |
| `android/app/src/sharedTest/java/com/ghostdesk/android/NearbyPairingPeers.kt` | edit | `testAccount`, `Peer.join` |
| `android/app/src/androidTest/java/com/ghostdesk/android/NearbyHubDeviceTest.kt` | edit | both tests |

**Edit instructions**

1. Set `2.3.0` in the three version files and `versionCode = 17`.
2. `phone-shots.py`: params `--serial` (required), `--package` (default `com.ghostdesk.android`), `--steps FILE` (JSON list of
   `{"name", "tap": "text or description" | "key": code | "swipe": [x1,y1,x2,y2,ms] | null}`), `--out DIR`. For each step do the action,
   wait 1.5 s, save `<name>.png` with `exec-out screencap -p`, read `uiautomator dump`, and list clickable nodes under
   48 dp and nodes whose bounds leave the screen. Stop with `{"error":"locked"}` when `dumpsys window` shows the keyguard. It
   never runs `am force-stop` (that switches off the accessibility service), never types and never installs. Every adb call has a
   15 s limit. Prints `{"shots":n,"small":[…],"outside":[…]}`.
3. `NearbyPairingPeers.kt`: keep derived accounts in a `ConcurrentHashMap<Pair<String,String>, …>` keyed by user and passkey, so
   each pair is derived once per run. `NearbyOwnerTest.theLatestDecisionCounts` must derive `"karim"/"another horse"` before it opens
   its connection. Reason: 600 000 PBKDF2 rounds take seconds on a Pixel 5 and outlast the connection's limit; both
   `theLatestDecisionCounts` and `NearbyAutoTest.threeDevices` fail there every time and pass on the computer.
4. `NearbyHubDeviceTest`: at the start of both tests, `assumeTrue("port 7445 is taken by the installed app", …)` by binding and closing
   `ServerSocket(7445)`.

**Do not touch:** `ROUNDS` in `NearbySrp.kt`; any time limit in `nearby/`.

**Verification**

```bash
node --experimental-default-type=module --test tests/version.test.mjs
python3 -m py_compile .blocks/phone-shots.py
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug :app:assembleDebugAndroidTest)
```

Pass when: all exit 0. On a connected phone, `threeDevices` and `theLatestDecisionCounts` pass; without a phone, note it for slice 23.

**Line cap:** `phone-shots.py` about 110 lines.

## Slice 2 — Shared gamepad page

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `web/pad/index.html`, `web/pad/pad.js`, `web/pad/pad.css` | create | page, `mountPad` |
| `web/gamepad.js` | edit | `padState`, `genericCodes`, `createKeyHolder` move out |
| `web/gamepad-logic.js` | create | the three functions above, unchanged |
| `web/index.html` | edit | one `modulepreload` line for `/gamepad-logic.js` |
| `web/i18n.js`, `web/i18n/*.json` | edit | `pad.close`, `pad.preset`, `pad.guide`, `pad.controller` through `.blocks/i18n-add.py` |
| `tests/pad.test.mjs` | create | tests below |

**Edit instructions**

1. Move the three pure functions to `web/gamepad-logic.js`; `web/gamepad.js` imports and re-exports them, so present tests keep
   their imports.
2. `pad/index.html` loads `../tokens.css`, `../gamepad.css`, `pad.css` and `pad.js`. Body: `<div id="gamepadLayer"></div>`, and a top bar
   of 40 px with the buttons Close, preset (Xbox, PlayStation, Generic as a menu), Edit layout, Guide. The id is the
   one `web/gamepad.css` styles; its rules are not copied.
3. `mountPad({ layer, bar, bridge })` in `pad.js` builds `createGamepadView({ layer, onPress: () => bridge.vibrate(8), onInput })`,
   `loadLayout(preset, orientation)`, `loadMapping()` and `openGamepadEditor` in the way `installGamepad` does, without dock, session or host
   checks. Orientation is `landscape` when width is greater than height.
4. `onInput(snapshot)`: for `xbox` and `playstation` call `bridge.pad(JSON.stringify(state), type)` with `state` as
   `{buttons, lx, ly, rx, ry, lt, rt}`, sticks -1..1 and triggers 0..1, at most once in 8 ms with the newest state always sent; for
   `generic` use `createKeyHolder` with an input whose `keyHold(code)`, `keyRelease(code)`, `mouseButtonDown(i)`, `mouseButtonUp(i)` call
   `bridge.key(code, true|false)` and `bridge.mouse(i, true|false)`.
5. Guide holds bit 8 (`guide` in `BUTTON_BITS`) while pressed. Changing the preset releases everything first, stores it under
   `ghostdesk.gamepad.preset` and calls `bridge.preset(name)`. `visibilitychange`, `blur` and `pagehide` release everything.
6. `window.padPhysical(on)` hides the layer and shows `pad.controller` while a real controller is used. `window.padBack()` returns true
   when it closed the editor or the menu.

**Do not touch:** `gamepad-view.js`, `gamepad-model.js`, `gamepad-edit.js`, `gamepad-wire.js`; the viewer's behaviour.

**Tests** (`tests/pad.test.mjs`, with the small DOM of `tests/gamepad-ui.test.mjs`): a press of `south` calls `bridge.pad` with `buttons` 1 and a
release with 0; Generic calls `bridge.key('Space', true)` then `false`; a preset change while a button is held sends neutral first;
`padBack()` is false with nothing open.

**Verification**

```bash
node --experimental-default-type=module --test tests/pad.test.mjs tests/gamepad.test.mjs tests/gamepad-ui.test.mjs tests/gamepad-edit.test.mjs tests/i18n.test.mjs
python3 scripts/minify-web.py --check
```

Pass when: `# fail 0` and exit 0. **Line cap:** `pad.js` about 220, `gamepad.js` gets shorter.

## Slice 3 — Gamepad page in the app

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/build.gradle.kts` | edit | task `padAssets` |
| `A/ui/remote/GamepadPane.kt` | rewrite | `GamepadPane` |
| `A/ui/remote/PadPage.kt` | create | `PadPage`, `PadBridge`, `padAsset` |
| `A/ui/remote/PhysicalPad.kt` | create | `PhysicalPad`, moved unchanged |
| `A/ui/remote/GamepadParts.kt` | delete | — |
| `A/remote/GamepadState.kt`, `AT/GamepadStateTest.kt` | edit | keep `GamepadPacer` and `PadBits`; remove `GamepadState` and its tests |
| `A/data/Models.kt` | edit | comment of `gamepadType` |
| `AT/PadPageTest.kt` | create | tests below |

**Edit instructions**

1. `padAssets` copies `web/pad/**`, `web/gamepad*.{js,css}`, `web/tokens.css`, `web/i18n.js`, `web/i18n/*.json` into
   `generated/padAssets/padroot/` with the same relative paths; add the folder as an asset source and make `preBuild` depend on it, as
   `castAssets` does.
2. `PadPage` shows a `WebView` with JavaScript and DOM storage on, file and content access off, loading
   `https://pad.ghostdesk.invalid/pad/index.html`. `shouldInterceptRequest` answers every request: `padAsset(path)` maps to `padroot/<path>`,
   refuses `..` and unknown types with 404, and any other host gets 404. `shouldOverrideUrlLoading` returns true.
3. `PadBridge` (`@JavascriptInterface`, name `GhostDeskPad`): `pad(json, type)`, `key(code, down)`, `mouse(i, down)`, `vibrate(ms)`, `preset(name)`,
   `close()`. Each posts to the main thread. `pad` parses into `ControllerSnapshot` with every value brought into its range; bad JSON is ignored.
   `key` takes only codes of `^[A-Za-z0-9]{1,24}$`; `mouse` only 0 to 2.
4. `GamepadPane(output, onExit)` keeps `WholeScreen`, the `PhysicalPad` wiring and the pacer loop. `pad` offers to the pacer unless a real controller
   is used; `key` calls `output.key(code, 0, down)`; `mouse` calls `output.button(i, down)`. On dispose: release held keys and buttons, then the
   neutral state and `gamepad(null, type)` as today.
5. `preset("xbox")` stores `gamepadType = 1`, `playstation` 2, `generic` 3. With 3 no virtual controller is created. `BackHandler` asks
   `padBack()` first.
6. A page that does not load within 5 s, or a crashed renderer (`onRenderProcessGone` returns true), shows "The gamepad could not be
   shown." with `Close`.

**Do not touch:** `RemoteWire.kt`, `RemoteSender.kt`, `ViewerActivity.kt`.

**Tests:** `padAsset` accepts `/pad/pad.js` and `/i18n/fr.json`, refuses `/../x`, `/pad/%2e%2e/x` and `/pad/x.exe`; bridge values above range are clamped;
a bad code is dropped.

**Verification:** Android command above, and `(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:minifyReleaseWithR8)`. Pass when: exit 0.
**Line cap:** `GamepadPane.kt` about 170, `PadPage.kt` about 180.

## Slice 4 — Compact remote screen

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/ui/remote/RemoteScreen.kt` | edit | `RemoteScreen`, `Controls`; remove `WayChoice` |
| `A/ui/remote/RemoteBar.kt` | create | `WayButton`, `ModeRow`, `RemoteTab` |
| `A/ui/remote/RemoteTv.kt` | create | `TvRemote`, `tvAction`, `HELD_BACK_MS`, moved unchanged |
| `A/ui/remote/RemotePad.kt` | edit | `RemotePad` sizes |

**Edit instructions**

1. `WayButton(bluetooth, onChoose)`: an `IconButton` in the top bar's `actions` with `Icons.Outlined.Wifi` or `Bluetooth` and the description
   "Connected over Wi-Fi. Change" (or "over Bluetooth"). It opens a `DropdownMenu` with `Wi-Fi` and `Bluetooth`, the present one ticked. Shown only
   when `id != null` and not on a television.
2. The top bar is 56 dp high; under the name stands one line: "Connected", "Connecting…" or the reason, `labelSmall`.
3. `ModeRow(tab, onTab)`: four equal cells of 48 dp height, each an icon of 20 dp beside its label (`Gamepad`, `Keyboard`, `TouchApp`,
   `SettingsRemote`); the chosen one has `surfaceContainerHigh` and `shapes.small`. At font scale 1.3 and above only icons are shown, with
   the label as description. It replaces `TabRow`.
4. Notes move into one line above the content with an icon; `UinputCommand` stays.
5. `RemotePad`: use `BoxWithConstraints`; the ring is `min(maxWidth * 0.72, maxHeight * 0.44)` between 200 and 300 dp, keys scale with it, and
   the three rows spread over the remaining height. No scrolling at 360 x 640 dp and font scale 1.0.

**Do not touch:** `RemotePresser`, output classes, `BluetoothPane.kt`.

**Verification:** Android command. By picture: content starts at most 112 dp below the status bar. **Line cap:** `RemoteScreen.kt` about 230.

## Slice 5 — Keyboard with trackpad and keys

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/ui/remote/TypingPane.kt` | rewrite | `TypingPane`; keep `typedChange`, `TYPING_GUARD` |
| `A/ui/remote/KeyRows.kt` | create | `KeyRows`, `KeyRow`, `KeyCap` |
| `A/remote/StickyKeys.kt` | create | `StickyKeys` |
| `A/ui/remote/TrackpadPane.kt` | edit | split into `Trackpad(output, modifier)` and `TrackpadPane` |
| `AT/StickyKeysTest.kt` | create | tests below |

**Edit instructions**

1. `Trackpad(output, modifier)` is the present surface with its gestures. `TrackpadPane` is `Trackpad` with weight 1, and `ClickRow(output)`: Left, Middle,
   Right, 48 dp high, held while pressed. The long hint is shown once and stored in `rememberSaveable`.
2. `StickyKeys`: per modifier `OFF`, `ONCE` or `LOCKED`; `tap(mod)` goes OFF → ONCE → LOCKED → OFF; `mods` is the sum of `RemoteWire.SHIFT|CTRL|ALT|META`;
   `used()` turns ONCE to OFF.
3. `KeyRows(output, sticky)` has two rows of 44 dp caps (48 dp touch area). Row A by mode: normal `Esc, Tab, ←, ↑, ↓, →, Del`; `Fn` `Home, End,
   PgUp, PgDn, Ins, PrtSc, Bksp`; `F` F1 to F12, scrolling sideways. Row B: `Ctrl, Alt, Shift, Super, Fn, F1–12`. DOM codes: `Escape, Tab, ArrowLeft,
   ArrowUp, ArrowDown, ArrowRight, Delete, Home, End, PageUp, PageDown, Insert, PrintScreen, Backspace, F1…F12`.
4. A key press sends `key(code, sticky.mods, true)`, then on release `false` with the same `mods`, then `used()`. Arrows, Del and Bksp repeat like
   `REPEATS` in `RemotePad.kt` (400 ms, then every 80 ms).
5. In `TypingPane`, when `sticky.mods` is not 0 or only Shift, and one letter or digit was inserted, send its key (`KeyA`…, `Digit0`…) with the modifiers in
   place of text; everything else goes as text as today and leaves the modifiers.
6. Layout from top: `Trackpad` with weight 1 and at least 140 dp, `ClickRow`, `KeyRows`, then the phone's keyboard (`imePadding` is on the parent). The typing
   field stays 1 dp and focused; a keyboard icon in `ClickRow` shows or hides the phone's keyboard. In landscape below 480 dp height the trackpad stands left of
   the keys. Hide `Trackpad` and `ClickRow` when `!state.pointer`.

**Do not touch:** `HidKeymap.kt`, `RemoteWire.kt`.

**Tests:** the three states of a tap; `used()` keeps LOCKED; two modifiers add up; a typed `c` with Ctrl gives `KeyC` with 2; `é` with Ctrl stays text.

**Verification:** Android command. **Line cap:** each file below 240.

## Slice 6 — Bottom bar and Devices page

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/AppNav.kt` | edit | `AppNav`; the dialogs move out |
| `A/AppDialogs.kt` | create | `AppDialogs`: add/edit, stranger, share, link banner, requests |
| `A/AppRoutes.kt` | edit | `AppRoute.Hub` gets `tab`; `MainTab`; `routeOf`, `word` |
| `A/ui/shell/MainShell.kt` | create | `MainShell`, `MainBar` |
| `A/ui/hub/HubScreen.kt` | edit | top bar, list |
| `A/ui/hub/HubParts.kt` | create | `TransferProgressCard`, `EmptyHubState`, moved unchanged |
| `A/ui/chat/ChatListScreen.kt` | edit | optional `onBack` |
| `AT/RouteTest.kt` | create | tests below |

**Edit instructions**

1. `enum class MainTab { DEVICES, CHATS, FOLDERS, SETTINGS }`. `AppRoute.Hub` becomes `data class Main(val tab: MainTab)`; stored as `main:<TAB>`; the old
   word `hub` still reads as `DEVICES`.
2. `MainShell(tab, unread, onTab, content)`: a `Scaffold` with a Material 3 `NavigationBar` (64 dp, `surface`, top hairline) and a badge for `unread`. On a
   window at least 600 dp wide a `NavigationRail` at the left takes its place. Choosing a tab replaces the bottom entry of the stack; Back on a tab other than
   Devices goes to Devices.
3. Until slices 9 and 10, FOLDERS shows the present `SharesScreen` and SETTINGS opens the present sheet, so every slice works by itself.
4. `HubScreen`: remove the chat, refresh and settings icons and `WalkieEntry`. The top bar keeps the title, the count and an overflow with `Add by link` and
   `Bluetooth remote`; the round button for `Add by link` goes away. Wrap the list in `PullToRefreshBox`. The own code moves to the end of the list with a `Copy` button.
5. With one or two devices the cards are large: 56 dp icon, name in `titleLarge`, state, and three direct buttons (`Control` on computers, `Remote`,
   `Chat`) 48 dp high. With three or more the present compact card is used.
6. Television: `TvHome` is unchanged and has no `MainShell`. Until slice 7 the overflow holds `Walkie-talkie`.

**Do not touch:** `HubDevices.kt`, `HubViewModel.kt`, `TvHome.kt`.

**Tests:** `routeOf("hub")` is Devices; each tab survives `word` and `routeOf`; a chat notification puts its thread above the present tab.

**Verification:** Android command. **Line cap:** `AppNav.kt` below 300, `HubScreen.kt` below 280.

## Slice 7 — Walkie-talkie behind the left handle

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/ui/shell/SidePages.kt` | create | `SidePages`, `EdgeHandle` |
| `A/ui/walkie/WalkieScan.kt` | create | `WalkieScan`, from `WalkieEntry` |
| `A/ui/walkie/WalkieParts.kt` | edit | `WalkieEntry` removed |
| `A/ui/walkie/WalkieScreen.kt` | edit | parameter `onHold` |
| `A/AppNav.kt`, `A/ui/hub/HubScreen.kt` | edit | use `SidePages`; overflow entry removed |

**Edit instructions**

1. `SidePages(open, onOpen, locked, side, content)` is a `HorizontalPager` with two pages: 0 the walkie-talkie, 1 Devices; it starts at 1. `userScrollEnabled` is
   `!locked`. Only the Devices tab uses it, and not on a television. Page 0 covers the bottom bar.
2. Page 0 is composed only while it is at least partly visible, so its scanning and volume key do not run behind Devices.
3. `EdgeHandle(channelOpen, onClick)`: at the centre of the left edge, 20 x 64 dp, right corners 12 dp round, `surfaceContainerHigh` with a hairline, the icon
   `SettingsInputAntenna` 14 dp. Touch area 48 x 96 dp with `systemGestureExclusion()`. A tap animates to page 0 in 250 ms; without animation when the system has
   them off. Description: "Walkie-talkie", plus ", channel open" with a channel, when it also shows an 8 dp dot in `tokens.success`.
4. The list's start padding does not change; the handle lies above it. It fades to 40 % while the list scrolls.
5. `WalkieScreen(onBack, onHold)` reports `hold.held`; `SidePages` gets it as `locked`. `BackHandler` on page 0 goes to page 1.
6. `WalkieScan(state, onScan)` keeps the present scan loop of `WalkieEntry` on Devices, so cards still show who has a channel open. The route `WALKIE` stays for the
   television and for notifications.

**Do not touch:** `WalkieService.kt`, `WalkieLine.kt`, `MainActivity.dispatchKeyEvent`.

**Verification:** Android command. By hand on a phone with gesture navigation: the handle opens the page, the edge above and below it is still Back,
holding the talk key and moving the finger changes no page. **Line cap:** `SidePages.kt` about 170.

## Slice 8 — Walkie-talkie screen and invitations

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/ui/walkie/WalkieScreen.kt` | edit | `WalkieScreen` keeps state, microphone, hold; the drawing moves out |
| `A/ui/walkie/WalkieChannelView.kt` | create | `ChannelView`, `MemberRow`, `TalkArea` |
| `A/ui/walkie/WalkieLobby.kt` | create | `LobbyView`, `NewChannelDialog` |
| `A/ui/walkie/InviteSheet.kt` | create | `InviteSheet`, `inviteRows`, `InviteRow` |
| `A/ui/walkie/WalkieOptions.kt` | create | `WalkieOptions` |
| `AT/InviteRowsTest.kt` | create | tests below |

**Edit instructions**

1. The olive look and `RadioTokens` stay; the framed case, screws and hatch go. Background `radio.panel` to the edges. Top bar: Back, the channel name
   (else "Walkie-talkie"), then an options icon and the on/off switch.
2. `ChannelView`, a `Column` without scrolling: `MemberRow` (weight 0.24): 48 dp round initials in a `LazyRow`, the speaker with an amber ring and the level, own
   one marked "You"; the state line (`words` of today) with the seconds left; `TalkArea` (weight 1): the talk key at `min(maxWidth * 0.7, maxHeight)` up to 280 dp;
   a row of 56 dp with `Invite` (filled amber) and `Leave` (outlined).
3. `LobbyView`: channels in reach as cards of 72 dp with `Join`; with none, the ghost and "No channel in reach". One large button `Open a channel` at the
   bottom opens `NewChannelDialog`: an `AlertDialog` with the field (24 characters), focused, `Open` also by the keyboard's Done key. Dialogs
   move above the keyboard by themselves, which solves F5.
4. `inviteRows(devices, paired, friends, members, asked)` returns rows `(id, name, state)` with `state` `CAN`, `ASKED`, `INSIDE` or `OFFLINE`, sorted by that order
   and then by name. Known devices without a live entry are `OFFLINE`. A member counts as inside when its device name equals the member's
   name; without a match the row stays `CAN`.
5. `InviteSheet`: a `ModalBottomSheet` titled "Invite to <channel>" with 56 dp rows, icon, name and the state's button. `Invite` calls
   `walkie.invite(id)`: null sets `ASKED` for 60 s, else the text is shown in that row. It closes by itself when the channel ends.
6. `WalkieOptions`, a small sheet: `Volume key talks`, and the callsign as text. Remove `Invitees`, `Inside`, `Case`, `RadioScrew`, `RadioHatch`.

**Do not touch:** `TalkHold`, `talkKeyState`, `TalkKey`'s semantics, the microphone rules, `walkie/`.

**Tests:** order and states of `inviteRows`; an offline friend is listed; the own phone never is.

**Verification:** Android command with `WalkieTest`. By picture at 360 x 640 dp: `Invite`, `Leave` and the talk key are fully visible.
**Line cap:** `WalkieScreen.kt` below 230, the others below 200.

## Slice 9 — Folders page

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/ui/folders/FoldersTab.kt` | create | `FoldersTab`, `DeviceFolderRow` |
| `A/ui/folders/SharesScreen.kt` | edit | `SharesList` (from `SharesScreen`), `ShareRow`; `folderName` and `shareFolder` stay |
| `A/ui/folders/ShareSheet.kt` | create | `ShareSheet` |
| `A/folders/SharePath.kt` | create | `readablePath` |
| `A/AppNav.kt`, `A/ui/settings/SettingsSheet.kt` | edit | tab FOLDERS; `Folders I share` and `onOpenShares` removed |
| `AT/SharePathTest.kt` | create | tests below |

**Edit instructions**

1. `FoldersTab(onOpenDevice)` has a title and a two-part `SingleChoiceSegmentedButtonRow`: `Shared by me` (default) and `From my devices`; the choice is
   `rememberSaveable`.
2. `SharesList`: a filled button `Share a folder`; then one 72 dp `ShareRow` each: folder icon, name, `readablePath`, and "Download only · 2 devices" (level word of
   `levelWord`, device count, "nobody yet" for none). A tap opens `ShareSheet` with `LevelChoice`, `DeviceSwitches` and `Stop sharing` in
   `tokens.danger`, asked about once.
3. A new share opens its sheet at once, because no device can see it before one is ticked.
4. `readablePath(treeId)`: `primary:Download/Quick Share` → `Phone storage › Download › Quick Share`; another volume → `SD card › …`; an id without a colon or
   from another provider → the name only.
5. `From my devices`: own devices and friends, online first; a tap opens `FolderScreen` for it. Offline rows are grey and say `Offline`.
6. The television keeps the route `SHARES`, which shows `SharesList` with a top bar.

**Do not touch:** `FolderHost.kt`, `ShareStore.kt`, `ShareTree.kt`, `FolderScreen.kt`.

**Tests:** the four cases of `readablePath`. **Verification:** Android command. **Line cap:** each below 230.

## Slice 10 — Settings pages

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/ui/settings/SettingsTab.kt` | create | `SettingsTab`, `SettingsPage`, `GroupRow` |
| `A/ui/settings/SettingsPages.kt` | create | `AccountPage`, `PrivacyPage`, `RemotePage`, `ConnectionPage`, `AppearancePage`, `AboutPage` |
| `A/ui/settings/UpdatePage.kt` | create | `UpdatePage`, the update code moved unchanged |
| `A/ui/settings/SettingRow.kt` | create | `SettingSwitchRow`, moved |
| `A/ui/settings/SettingsSheet.kt` | delete | — |
| `A/AppNav.kt`, `A/AppRoutes.kt` | edit | `AppRoute.Settings(page)`; `showSettings` removed |

**Edit instructions**

1. `enum class SettingsPage { ACCOUNT, PRIVACY, REMOTE, CONNECTION, APPEARANCE, UPDATES, ABOUT }`; each is a route `settings:<PAGE>` with its own top bar and Back.
2. `SettingsTab` lists the groups as 72 dp rows: icon, title, and a line with the present state: Account and devices ("faycal · 1 device"), Privacy ("Everyone nearby"),
   Remote control ("On" or "Off"), Connection ("Bluetooth off"), Appearance ("Dark"), Updates ("v2.3.0"), About and logs.
3. Contents. ACCOUNT: `AccountSetting`, `PairedDevices`, the own code. PRIVACY: `WhoChoice`, `Receive in the background`. REMOTE: `RemoteSettings`. CONNECTION:
   `Use Bluetooth when there is no network`, `Auto-reconnect last computer`, `Auto-sync clipboard`. APPEARANCE: Dark/Light, `Keep screen awake`. UPDATES: as today. ABOUT:
   credits and `App logs & monitoring`.
4. When remote control is off, the REMOTE row has a warning colour and its page starts with what stops working without it: controlling this phone and
   `View screen` of it.
5. The television shows the same pages in place of the dialog, with `tvPadding()`.

**Do not touch:** names, defaults or storage of `AppSettings`; the permission flow of `receiveInBackground` and Bluetooth.

**Verification:** Android command; then `grep -rn "SettingsSheet" android/app/src` prints nothing. Every one of the switches and buttons above exists once.
**Line cap:** each below 260.

## Slice 11 — Device sheet, sound and cast

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/ui/hub/DeviceSheet.kt` | create | `DeviceSheet`, `ActionTile`, `deviceTiles`, `deviceRows` |
| `A/ui/hub/DeviceCard.kt` | edit | `CardMenu` becomes a button that opens the sheet; `HubActions.onScreen` added |
| `A/AppNav.kt` | edit | `itemActions` passes `onScreen = null` until slice 15 |
| `A/ui/av/AvScreen.kt`, `A/ui/cast/CastScreen.kt` | edit | layout only |
| `AT/DeviceSheetTest.kt` | create | tests below |

**Edit instructions**

1. `deviceTiles(actions, computer)` returns, in this order and only when not null: `View screen`, `Control` (computers: `onOpen`), `Remote`, `Chat`, `Send files`, `Folders`,
   `Sound & camera`, `Cast`. `deviceRows` returns `Paste to clipboard`, `Pair again`, `Add friend`, `Edit`, `End friendship`, `Remove`; the last two in `tokens.danger`.
2. `DeviceSheet`: a `ModalBottomSheet`; a header with icon, name, state and code; tiles in a `FlowRow` of three (font scale 1.3 and above: two) with 88 dp height, icon 24 dp and
   label; a hairline; the rows of 48 dp. The question about ending a friendship stays as today. A long press on a card opens the sheet too.
3. `AvScreen`: one card with a large round button 120 dp, "Play this phone's sound on <name>", and the state under it; the sentence about microphone and camera
   becomes a line with an icon. Without support or offline: a `GhostState`.
4. `CastScreen`: first two large cards, `Choose a file` and `Paste a link` (the field appears inside the second); then `Cast to` with device chips;
   the `Cast` button spans the width at the bottom, above the keyboard. The running state keeps its controls.

**Do not touch:** `CastService`, `CastSending`, `AvService`, `ConsentActivity`.

**Tests:** order and hiding of tiles and rows for an own computer, an own phone, a friend and a stranger. **Verification:** Android command.

## Slice 12 — Contract C10 and Linux picture

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `icm/docs/nearby-services.md` | edit | new `## C10 — screen`; a row in the table of C2; a line in B3 |
| `linux/src/util/gd_png.h`, `linux/src/util/gd_png.c` | create | `gd_png_encode` |
| `linux/src/host/tr_host_still.h`, `linux/src/host/tr_host_still.c` | create | `tr_host_still` |
| `linux/tests/test_png.c`, `linux/CMakeLists.txt` | create / edit | test `test_png`, both builds |
| `linux/packaging/deb/build-deb.sh` | edit | `libpng16-16t64 | libpng16-16` in both `DLOPEN_DEPENDS` |

**Contract C10** (text for the document)

- `args` `{}`; `accept` args `{}`. OWN is let in, FRIEND is asked each time, STRANGER gets `unpaired`. A fast route only (`slow`). One at a time (`full`).
- The host then sends `{"t":"image","type":"image/png","width","height","bytes"}`, then kind `0x60` packets of at most 262 143 bytes, in order, together exactly
  `bytes`, then `bye` with `ended`. `bytes` is 1 to 33 554 432; `width` and `height` 1 to 16 384.
- Reasons: `unavailable` (locked, screen off, or no way to take it), `permission` (accessibility service off, or no saved screen permission of the desktop),
  `timeout` (15 s from `accept` to the last byte, checked by both sides).
- The asker checks the PNG signature and that the size in `IHDR` equals `width` and `height`.
- The host's owner sees a notification after each picture.

**Edit instructions**

1. `bool gd_png_encode(const uint8_t *pixels, uint32_t width, uint32_t height, uint32_t stride, uint32_t drm_format, bool y_invert, uint8_t **out, size_t *len)`: loads
   `libpng16.so.16` once with `dlopen`, uses `png_image_write_to_memory` over an own declaration of `png_image` (as the ABI headers of `src/encoder/` do),
   takes XRGB, ARGB, XBGR and ABGR 8888 as opaque RGB, and refuses other formats, sizes above 16 384 and results above 32 MiB. False without the library.
2. `const char *tr_host_still(tr_host_t *host, uint8_t **png, size_t *len, uint32_t *width, uint32_t *height)` returns NULL or a reason. Steps: locked session or screen off →
   `unavailable`; a desktop that needs the portal without a saved token (`tr_portal_token_load`) → `permission`; `tr_capture_create` for the primary display at
   30 fps, `tr_capture_disable_dmabuf`, no cursor, start; wait at most 5 s on a condition for the first frame with `shm_data`; copy it in the callback; stop and
   destroy the capture outside the callback; encode.
3. A mutex lets one picture run at a time; a second call returns `full`.
4. `test_png`: a 3x2 picture in all four formats and upside down, decoded again with the same library, gives the expected colours; a bad format is refused.
   The test is skipped (exit 77) without the library.

**Do not touch:** `src/capture/`, `tr_host_media.c`.

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full -R '^test_png$' --output-on-failure
```

Pass when: all exit 0. **Line cap:** `gd_png.c` about 180, `tr_host_still.c` about 190.

## Slice 13 — Linux service `screen`

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_screen.h`, `gd_screen.c`, `gd_screen_page.c`, `gd_screen_internal.h` | create | `gd_screen_new`, `gd_screen_serve`, `gd_screen_source` |
| `linux/src/services/gd_services.{h,c}` | edit | weak `gd_screen_*`, `gd_services_still(s, fn, user)` |
| `linux/src/host/tr_host_nearby.c` | edit | after `gd_services_screen_probe`: `gd_services_still` with `tr_host_still` |
| `linux/src/host/tr_host_hub.c` | edit | `GET /api/hub/screen/picture/<channel>` |
| `linux/tests/test_screen.c`, `linux/CMakeLists.txt` | create / edit | test `test_screen` |

**Edit instructions**

1. Register `{name "screen", fast_only true, quiet_ms 0}`. `judge`: stranger → `unpaired`; no source → `unavailable`; own → let in; friend → ask. `on_open` for an
   incoming channel checks trust again, then takes the picture on a worker thread, never on the channel's thread.
2. Sending: the JSON message, then chunks of 256 KiB, waiting while `tr_nearby_channel_backlog` is above 1 MiB; stop when the channel ends or after 15 s; then close with
   `ended`. Afterwards show `<name> looked at this screen` through `tr_notify_send`.
3. Receiving: accept the first `image` message only, with the limits of C10; grow the buffer to `bytes` once; more data, a wrong signature or `IHDR` ends with `invalid`. A
   finished picture stays in memory for 60 s, one for each device, and is wiped before it is freed.
4. Page actions: `shoot {"id"}` → `{"channel"}`; `drop {"channel"}`. State: `{"shots":[{"id","channel","state":"asking"|"loading"|"ready"|"failed","why","width","height","done","bytes"}]}`.
5. `GET /api/hub/screen/picture/<channel>` with the same permission check as `state` sends the bytes as `image/png` with `Cache-Control: no-store` and
   `X-Content-Type-Options: nosniff`; 404 when it is gone. Match the 16 hex digits exactly.
6. Tests, with two registries as in `test_av.c`: own device gets the picture byte for byte; friend is asked; stranger refused; over Bluetooth `slow`; a lying `bytes`, a
   wrong signature and data after the end are refused; the second request at once gets `full`; the picture is gone after `drop`.

**Do not touch:** `gd_remote*.c`, `nearby/` (12 services are allowed, this is the tenth).

**Verification:** both builds of slice 12, then `ctest --test-dir linux/build-full -R '^test_(screen|av|bt_services|host_hub)$' --output-on-failure`. **Line cap:** each below 350.

## Slice 14 — Android service `screen`

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/screen/ScreenService.kt` | create | `ScreenService`, `ScreenShot`, `ScreenPhase` |
| `A/screen/ScreenWire.kt` | create | `ScreenHeader`, `pngSize`, limits |
| `A/screen/ScreenSource.kt` | create | `ScreenSource`, `AccessibilityScreen` |
| `A/screen/ScreenHub.kt` | create | `createScreenService` |
| `A/remote/RemoteAccessibilityService.kt` | edit | `picture(done)`; `companion.screen()` |
| `android/app/src/main/res/xml/remote_accessibility.xml`, `res/values/strings.xml` | edit | `android:canTakeScreenshot="true"`; `remote_accessibility_description` |
| `A/nearby/NearbyHub.kt` | edit | `screen` property and `services.register(screen)`; `ownTailnetAddress` and `askWho` callers move to a new `A/nearby/NearbyLook.kt` when the file would pass 500 lines |
| `A/nearby/NearbyNotifications.kt` | edit | `showLooked(name)` |
| `AT/ScreenServiceTest.kt` | create | tests below |

**Edit instructions**

1. `ScreenService : NearbyServiceHandler`, `name = "screen"`, `requiresFast = true`; the same verdicts as slice 13. Android below 11 → `unavailable`; service off → `permission`; locked
   (`KeyguardManager.isKeyguardLocked`) or display off → `unavailable`.
2. `picture(done)` calls `takeScreenshot(Display.DEFAULT_DISPLAY, …)`, copies the hardware buffer to a software bitmap, closes the buffer, and compresses to PNG on a worker. Android
   allows one a second: on `ERROR_TAKE_SCREENSHOT_INTERVAL_TIME_SHORT` wait 1 s once. Any other error → `unavailable`.
3. A friend never gets a picture while `guarded()` is true, which means GhostDesk or its settings are on the screen → `unavailable`.
4. Sending in chunks of 256 KiB off the main thread; when `send` returns false because the queue is full, wait 20 ms and try again until 15 s are over.
5. Receiving: rules of C10. `state: StateFlow<ScreenShot?>` with `phase` `ASKING`, `LOADING(done, bytes)`, `READY(png, width, height)` or `FAILED(why)`. `ask(id)`, `cancel()`, `clear()`.
   Decoding happens in the screen, not here.
6. Tests with fake channels: a whole picture; the lies of slice 13; friend while guarded; one at a time; `timeout`.

**Security:** the wider accessibility description must say that own devices and accepted friends can take a picture of the screen. Users who switched the service on
before the update see the new text in the settings page of slice 10.

**Verification:** Android command and `:app:lintDebug`. **Line cap:** `ScreenService.kt` about 280, `NearbyHub.kt` at most 500.

## Slice 15 — Android picture screen

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/ui/screen/PictureScreen.kt` | create | `PictureScreen`, `ZoomPicture`, `pictureWords` |
| `A/screen/PictureFiles.kt` | create | `savePicture`, `sharePicture` |
| `A/AppRoutes.kt`, `A/AppNav.kt` | edit | `FeatureRoutes.SCREEN`; `onScreen` for own devices and friends |
| `android/app/src/main/res/xml/file_paths.xml` | edit | one more `<cache-path name="pictures" path="pictures/" />` for the present `FileProvider` |
| `AT/PictureWordsTest.kt` | create | one sentence for every reason |

**Edit instructions**

1. The route asks on entry and clears on leaving. While waiting: `GhostState(WORKING)` with "Waiting for <name>…" or a progress bar with megabytes.
2. Ready: black background, the picture at full resolution decoded with `ImageDecoder` (size limit: 16 384 for each side, 64 megapixels), pinch 1x to 8x, double tap 1x or 3x, pan with bounds. Top
   bar: Back, name and time. Bottom bar: `Refresh`, `Save`, `Share`, 56 dp.
3. `Save` writes `GhostDesk <name> yyyy-MM-dd HH.mm.ss.png` to `Pictures/GhostDesk` through `MediaStore` (Android 9 and older: the document picker). `Share` writes to
   `cache/pictures/`, whose older files are deleted first, and opens the system share sheet with read permission for that one file.
4. `pictureWords(why, name, computer)`: `permission` on a phone "Turn on GhostDesk's accessibility service on <name>." and on a computer "Start screen sharing on <name> once, then try again.";
   `unavailable` "<name> is locked, or its screen is off."; `slow`, `declined`, `timeout`, `full`, `unpaired`, `invalid` ("Update GhostDesk on <name>."), else "The picture could not be fetched."

**Verification:** Android command, `:app:lintDebug` and `:app:minifyReleaseWithR8`. By hand: phone to computer and computer to phone. **Line cap:** each below 260.

## Slice 16 — Desktop app shell and host bridge

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `desktop/package.json`, `desktop/bun.lock`, `desktop/tsconfig.json`, `desktop/build.ts` | create | scripts `dev`, `build`, `test`, `types` |
| `desktop/src/main/{main,window,host,state}.ts` | create | `createWindow`, `callHost`, `followState` |
| `desktop/src/preload/preload.ts`, `desktop/src/shared/api.ts` | create | `window.ghostdesk`, `HostCall`, `HubState` |
| `desktop/src/ui/{index.html,main.tsx,App.tsx}` | create | empty shell with the connection state |
| `desktop/test/host.test.ts` | create | tests below |
| `.gitignore`, `icm/_rules/11-stack-adapters.md` | edit | `desktop/{node_modules,dist}`; Bun, Electron, React, TypeScript with exact versions and the commands below |

**Edit instructions**

1. Bun is not on this computer. The executor asks the owner before installing it (`npm install -g bun`, from npm). Dependencies, exact versions through `bun add --exact`: `react`, `react-dom`; for
   development `electron`, `typescript`, `@types/react`, `@types/react-dom`, `@types/node`. No other package without a line in `changes.md` that says why. `trustedDependencies`: `electron` only.
2. `build.ts` calls `Bun.build` three times: main (`target: node`, format cjs, `electron` external), preload (the same), ui (`target: browser`, minified, hashed names) into `desktop/dist/`.
3. Window: 1180x760, smallest 420x640, background `#111113`, `contextIsolation: true`, `sandbox: true`, `nodeIntegration: false`, `webSecurity: true`, no menu bar. The ui is served from the scheme
   `app://ghostdesk/` (`protocol.handle`, files of `dist/ui` only) with the header `Content-Security-Policy: default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' blob: data:; font-src 'self'; connect-src 'none'; base-uri 'none'; form-action 'none'`.
   Refuse every permission request, new window and navigation; `openExternal` only for `https:` and `http:` addresses that the main process built itself. One instance only.
4. `callHost(call)` (`host.ts`): `HostCall` is a closed union of `{path, method, body}` built by named functions; the ui names a function and sends plain values, never a path. It reads the local key from the
   file that `tr_settings_local_key_path` names, for every call, sends it as `X-GhostDesk-Local` with `Host: 127.0.0.1:<port>` and the equal `Origin`, to `127.0.0.1` only, with a 10 s limit. The key is never
   logged, put in an error or given to the ui. Values are checked before use: ids `^[0-9a-f]{16,32}$`, texts by length.
5. `followState` keeps one waiting `GET /api/hub/state?since=` (30 s limit, wait 1, 2, 4, 8 s after a failure, `since=0` again after it) and one `GET /api/status` every 5 s while the window is visible; both go to the ui
   as `state`. `preload.ts` exposes `call(name, ...values)`, `onState(fn)`, `pickFile()`, `pickFolder()`, `copy(text)`, `savePicture(bytes, name)`.
6. No host: the ui shows the ghost, "GhostDesk is not running", and `Start GhostDesk`, which runs `ghostdesk up` with `execFile` and no shell.

**Tests** (`bun test`, against a small local HTTP server): the key header and the `Origin` are sent; a call to an unknown name and a bad id are refused; an error text never contains the key; `followState` starts again
from 0 after a failure.

**Verification**

```bash
(cd desktop && bun install --frozen-lockfile && bun run types && bun test && bun run build)
```

Pass when: exit 0. **Line cap:** each below 220. **Layer:** `ui/` imports only `shared/`; `main/` never imports `ui/`.

## Slice 17 — Design parts, devices and requests

**Files and symbols:** create `desktop/src/ui/theme/{tokens.css,base.css}`, `ui/parts/{Button,Icon,Row,Sheet,Dialog,Tabs,Switch,Empty,Ghost,Toast}.tsx`, `ui/shell/{Rail,Layout}.tsx`, `ui/devices/{DeviceList,DevicePage,deviceModel}.tsx`,
`ui/requests/Requests.tsx`, `ui/i18n.ts`, `desktop/test/devices.test.tsx`; create `.blocks/desktop-shots.py` and its line in `.blocks/INDEX.md`.

**Edit instructions**

1. `build.ts` copies `web/tokens.css` to `tokens.css` and `web/ghost.{js,css}`; colours come only from its variables. Icons are inline SVG with 1.75 stroke in one file, no icon package.
2. `Rail` (64 px): Devices, Chats, Folders, Walkie-talkie, Settings, each with icon, label and badge; keys Ctrl+1 to Ctrl+5. `Layout`: rail, list (280 px), content; below 720 px the rail lies at the bottom and list and content
   alternate.
3. `DeviceList` reuses `sortDevices` and `shownName` of `web/hub/hub-model.js`: groups `My devices`, `Friends`, `Nearby`, each row with icon, name, state and route. `DevicePage`: header, then the tiles of slice 11 in the same order.
4. `Requests`: prompts of the hub, file requests, access requests (`/api/nearby` of `tr_panel_nearby*.c`) in one queue at the top, with the sentences of the hub page. Buttons take no click for 500 ms after a request appears, Escape does not answer,
   and a new one never replaces the open one. While the window is hidden the main process shows a system notification.
5. `i18n.ts` loads the packs of `web/i18n/` and `web/i18n/hub/`; new words go in as `desk.*` through `.blocks/i18n-add.py`.
6. `desktop-shots.py`: params `--out`, `--state FILE`, `--sizes` (default `1180x760,420x640`), `--steps`; opens `desktop/dist/ui` in headless Chrome with a fake `window.ghostdesk`, saves pictures and reports errors, overflow and
   targets below 44 px, as `hub-shots` does.

**Verification:** the command of slice 16; `python3 .blocks/desktop-shots.py …` with no error and no overflow; `tests/i18n.test.mjs`.

## Slice 18 — Control, remote and `View screen`

**Files and symbols:** create `desktop/src/ui/remote/{RemotePage,Trackpad,Keys,Dpad,Pad}.tsx`, `ui/remote/keysModel.ts`, `ui/screen/Picture.tsx`, `desktop/test/{keys,picture}.test.tsx`; edit `shared/api.ts`, `main/host.ts`.

**Edit instructions**

1. `Control`: own and allowed computers through `/api/nearby/connect` as `tr_panel_nearby.c` does; the answered address opens in the browser through the main process.
2. `RemotePage`, one view without scrolling at 1180x760: left a trackpad of 60 % width, right the direction ring with Back, Home, Menu, volume and media keys, below it `KeyRows` with the rules of slice 5 (`keysModel.ts`, the same tests as
   `StickyKeysTest`). Below 720 px the parts are tabs. It connects on entry and ends on leaving, as `web/hub/remote.js`, and uses `remote-wire.js` and `createTrackpad` of `web/hub/`.
3. "Use this keyboard" sends every key while it is on; `Ctrl+Alt+Q` always ends it and stands on the button.
4. `Pad` mounts `mountPad` of `web/pad/pad.js` with a bridge to `remote/events`.
5. `Picture`: `screen/shoot`, progress from the state, then the bytes through the main process as a `blob:` address; wheel zoom to the pointer, drag to pan, `Refresh`, `Save` (file dialog), `Copy`. Leaving calls `screen/drop` and
   frees the address. Sentences as in slice 15.

**Verification:** the commands of slice 17 with steps for each view.

## Slice 19 — Chat, folders, sound and cast

**Files and symbols:** create `desktop/src/ui/chat/{ChatList,Thread}.tsx`, `ui/folders/{Shares,ShareSheet,Browse}.tsx`, `ui/av/SoundPage.tsx`, `ui/cast/{CastPage,CastBar}.tsx`, `desktop/test/{chat,folders,cast}.test.tsx`; edit `shared/api.ts`, `main/host.ts`.

**Edit instructions**

1. Each page has every action of its present counterpart (`web/hub/chat.js`, `folders.js`, `shares.js`, `av.js`, `cast.js`) and uses the pure parts `chat-model.js`, `folders-model.js` and `cast-model.js`. Before writing, list the counterpart's `post(…)` calls in
   `changes.md`; the slice is done when each has its place.
2. Chat: threads at the left with unread counts, messages in the middle, the field always visible; Enter sends, Shift+Enter makes a new line.
3. Folders: `Shared by me` with rows and a sheet as in slice 9; `Browse` as a table with name, size and date, a path to click on, and dropping files to upload where the level allows it.
4. Text from other devices is only ever a React text node; `dangerouslySetInnerHTML` is forbidden and checked by a test that searches `src/ui`.

**Verification:** the commands of slice 17 with steps for each view.

## Slice 20 — Walkie-talkie and settings

**Files and symbols:** create `desktop/src/ui/walkie/{Walkie,Channel,Lobby,InviteDialog}.tsx`, `ui/settings/{Settings,Account,Privacy,DirectLink,Startup,Updates,About}.tsx`, `desktop/test/{walkie,settings}.test.tsx`; edit `shared/api.ts`, `main/{host,autostart}.ts`.

**Edit instructions**

1. The walkie-talkie as in slice 8: channel, members, a large key (held by pointer or Space), `Invite` as a dialog with the rows of `inviteRows`, `Leave` always visible. The talk ends on blur, hiding, leaving and pointer cancel. It uses
   `walkie-model.js`.
2. `DirectLink`: switch, port, address choice, `Copy link`, new code, and the code hidden until `Show`, through `/api/direct` and `/api/status`. Connected devices with `Disconnect` (`DELETE /api/sessions/<id>`).
3. `Account` and `Privacy`: `/api/nearby/account`, `/api/nearby/who`, `/api/nearby/unpair`. The passkey stays in the component's state until it is sent, is cleared afterwards and never logged.
4. `Startup`: start at login as `autostart_toggle_worker` of `tr_panel_actions.c` does it. `Updates`: `/api/update/check` and `/install`. `About`: version, licence, link.

**Verification:** the commands of slice 17 with steps for each view; `changes.md` has a table of all actions of `tr_panel_*.c` with their new place.

## Slice 21 — Desktop package and start

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/packaging/deb/build-desktop-deb.sh` | create | package `ghostdesk-desktop` |
| `linux/packaging/ghostdesk-desktop.desktop` | create | — |
| `linux/src/main.c`, `linux/src/cli_desktop.c` | edit / create | `cmd_panel` calls `gd_desktop_open`; `--classic` |
| `scripts/build-local-deb.sh`, `.github/workflows/{ci,release}.yml` | edit | build, test and package `desktop/` |
| `linux/tests/test_cli_desktop.c`, `linux/CMakeLists.txt` | create / edit | test `test_cli_desktop` |

**Edit instructions**

1. The package holds Electron's runtime of `desktop/node_modules/electron/dist` and `desktop/dist` in `/usr/lib/ghostdesk-desktop/`, a link `/usr/bin/ghostdesk-desktop`, the menu entry, the icon and the licences of Electron and Chromium. `chrome-sandbox` is
   root's with mode 4755. `Depends: ghostdesk (= <version>)` and Electron's libraries. Languages other than those of requirement 19 are removed.
2. `ghostdesk panel` without options: when `/usr/bin/ghostdesk-desktop` can be run and a graphical session exists, `execv` it; otherwise, and with `--classic` or any present option, the Cairo panel. The headless build has neither.
3. While `ghostdesk-desktop` is installed its menu entry takes the name `GhostDesk`; `ghostdesk.desktop` gets `NoDisplay` through a `dpkg-divert` in `preinst` and `postrm`.
4. CI: a job `desktop` with a pinned Bun version runs the command of slice 16. The release builds `ghostdesk-desktop_<version>_{amd64,arm64}.deb`; the `latest.json` step keeps matching only `ghostdesk_*.deb` for the host update, and the
   update page of slice 20 names the desktop package when it is installed.

**Do not touch:** the contents of the two present packages, the update signature and the OTA rules.

**Verification:** both Linux builds, `ctest -R '^test_cli_desktop$'`, `bash linux/packaging/deb/build-desktop-deb.sh --version 2.3.0 --out-dir dist`, and `dpkg-deb -c` shows `chrome-sandbox` with `-rwsr-xr-x root/root`. Installing it needs the owner's
password and is part of slice 23.

## Slice 22 — Viewer dock, words, docs and site

**Files:** `web/dock.css`, `tests/hud.test.mjs`; `icm/docs/{features,history,roadmap-todos}.md`, `icm/docs/site-coverage.json`, `site/{index,features}.html`; `AGENTS.md`, `android/CONTEXT.md`, `linux/CONTEXT.md`, `web/CONTEXT.md`, new `desktop/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`.

**Edit instructions**

1. F12: with the dock open the stats pill moves below it (`top: calc(<dock bottom> + 8px)`) or, when the dock shows the same numbers, is hidden. First check with `.blocks/web-shots.py --states dock,hud,gamepad` that it happens outside the block too; if only the
   block shows it, correct the block instead and write that down.
2. Catalog: new entries `View screen` and `Desktop app`; changed entries for the hub, walkie-talkie, remote, gamepad, folders and settings, with what was really tested.
3. Site: new pictures of phone and desktop made with the blocks, the section for the next release, `site-coverage.json`. `AGENTS.md`: the row `desktop/`, below 60 lines.
4. `history.md`: one entry. Contexts stay below 80 lines each.

**Verification**

```bash
node --experimental-default-type=module --test tests/*.test.mjs
python3 tests/web_smoke.py && python3 scripts/minify-web.py --check
python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py
```

## Slice 23 — Full tests, device pass, security review

1. Every command under "Commands" of `icm/_rules/11-stack-adapters.md`, with the new ones for `desktop/`. Independent suites run at the same time. Fix real failures.
2. Phone, unlocked and charged above 40 %: update the app in place (`pm install -r`, never `force-stop`, never uninstall the real app), then `phone-shots` for every screen at font scale 1.0 and 1.5 and back to the owner's value; look at every picture. The
   instrumented tests run in the debug app, which is removed afterwards.
3. By hand with the owner: the list under Acceptance in the spec, and what 2.1.0 and 2.2.0 left open (`icm/_archive/runs/2026-12-26-cast-and-tv/03-implement/changes.md`, "Real-device checklist"). Tests in airplane mode need a USB cable, as the
   phone is reached over Wi-Fi.
4. Security review of: the local key in Electron, the page's rules, the picture (who, limits, memory, notification), the accessibility text, the gamepad page's requests, `chrome-sandbox`.
5. Then `icm/specs/04-verify/CONTEXT.md`.

## Final gated step (irreversible — fresh explicit approval required)

- [ ] Push to `main`; release `v2.3.0`; install `ghostdesk` and `ghostdesk-desktop` on this computer (needs the owner's password).

## Risks

- **Two interfaces on the computer** until the Cairo panel is retired. Slice 20's table shows when that is possible.
- **Electron:** about 100 MB more and regular security updates. It stays a separate package, so nobody has to take it.
- **Left edge:** some phones have a wider Back area. The swipe over the list and the tap on the handle work without the edge.
- **`takeScreenshot`** needs Android 11 and the accessibility service; the update changes what that service may do, which the text must say.
- **Gamepad in a WebView:** more delay than a native view is possible. Slice 3 is measured by hand in slice 23; the viewer uses the same path today.
- **Size of the run:** 23 slices. Phone (1 to 11), `View screen` (12 to 15) and computer (16 to 21) can each be released alone.
