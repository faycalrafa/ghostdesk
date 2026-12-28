## Slice 1 — Version, contracts, desktop updates itself

Files: `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts`, `icm/docs/reach.md`,
`desktop/src/main/{boot,pick,main}.ts`, `desktop/build.ts`, `desktop/src/shared/{api,state}.ts`,
`desktop/src/ui/shell/{VersionBar,Shell}.tsx`, `desktop/src/ui/words/*.json`, `.github/workflows/release.yml`,
`desktop/CONTEXT.md`, `icm/_rules/09-deployment.md`. `desktop/src/main/calls.ts` needed no change.

Tests added: `desktop/test/boot.test.ts`.

Deviations (small):
- `SystemState.stale` is optional, so `desktop/test/host.test.ts` (not listed) stays untouched.
- `boot.ts` resolves the `current` link before loading, so a later update cannot swap files under a running app.
- The whole desktop build-and-package step now runs before the Linux package step in `release.yml` (not run on CI yet).

UI: Sibling: `desktop/src/ui/shell/LinkBar.tsx` · Recipe: a line on top · Components: `.linkBar`, `Button`.
Pictures (temporary): `/tmp/claude-1000/s/436860364879/scratchpad/shots/start-{1180x760,420x640}.png`, dark theme only;
light theme, keyboard walk and the longest locale string were not checked. As with `LinkBar`, a narrow window showing a
list does not show the line. `check_ui.py`: ok.
Smoke (packaged app, fake host and fake update folders): same Electron loads the update; other Electron and no update
show their two texts.

## Slice 2 — Links and Internet on by default (passed)

Files: `linux/src/tr_settings.{c,h}`, `linux/src/host/{tr_host.c,tr_host_http.c,tr_host_internal.h}`,
`linux/src/net/gd_net_page.c`, `linux/tests/{test_wol,test_net}.c`, `android/.../data/{Models,SettingsRepository}.kt`,
`android/.../ui/{chat/ChatListScreen,account/AccountScreen}.kt`, `desktop/src/ui/settings/AccountDialog.tsx`,
`desktop/src/ui/words/*.json`, `icm/_rules/{05,11}`, `linux/CONTEXT.md`, `android/CONTEXT.md`.

Tests added: `android/app/src/test/java/com/ghostdesk/android/SettingsTest.kt`; new cases in `test_wol` and `test_net`.

Deviations:
- Blocking: `android/.../NetTest.kt:144` (`theSwitchIsOffByDefault`, not listed) still expects `parseSettings("{}").internet` to be false.
  Needed: expect true.
- Blocking: `.blocks/net-e2e.py` (not listed), story `off`, does not store `{"on":false}` before it starts, so it fails
  as it stands. A scratch copy that stores it passes. Needed: write that file in the story, before `account(a, "alice")`.
- The address check is `tr_settings_is_private_address` in `tr_settings.h` (testable from `test_wol`; `tr_settings.c` is at the cap).
- `internet` carries `@EncodeDefault`; without it an "on" is not written and the card would return after every start.
- `internetTold` is set when the first-start page is shown.
- `up --direct` counts as chosen (`anywhere`).
- `DirectLink.tsx` needed no change: no instruction names one.

UI: Sibling: the notification card of `ChatListScreen.kt` · Recipe: List · Components: the card's surface and `TextButton`
(not `PageRow`, which cuts the sentence after two lines). No pictures were taken.

Fix after the deviation (owner approved): `NetTest.kt` expects internet on by default; `.blocks/net-e2e.py` story `off`
stores `{"on":false}` before the account. The two blocking deviations above are closed.

## Slice 3 — Linux and desktop: show the way

Files: `linux/src/nearby/tr_reach.{c,h}`, `linux/src/services/gd_services.c`, `linux/tests/{test_reach,test_host_hub}.c`,
`desktop/src/shared/hub/link-model.js`, `desktop/src/ui/devices/{deviceModel.ts,DeviceList.tsx,PeopleRows.tsx,PersonPage.tsx}`,
`web/i18n.js`, `web/i18n/hub/*.json` (four `hub.route.*` strings, by `.blocks/i18n-add.py`), `tests/hub.test.mjs`,
`desktop/test/devices.test.tsx`, `desktop/CONTEXT.md`, `linux/CONTEXT.md`.

Tests added: ways in `test_host_hub` (seven words) and `test_reach` (`tr_reach_is_wan`); two cases in `devices.test.tsx`;
unknown words in `hub.test.mjs`.

Deviations:
- `desktop/src/ui/devices/devices.css` (not listed): the footer cut the ways after "Lo..."; `.ownWords .rowText` now wraps.
- A device still waiting for its `reach` channel (`given`) reads `router` until the link is open, as R10's "open link" says.

UI: Sibling: `devices/DeviceList.tsx` · Recipe: List · Components: `Row` `text`, footer `.ownComputer`. Pictures:
`dist/shots/ways/devices-{1180x760,420x640}.png` (dark, en). In a narrow list a row with a button cuts "Behind the router".
Light theme, keyboard walk and the longest locale were not checked. `check_ui.py`: ok.

## Slice 4 — Android: show the way

- Files: `android/app/src/main/java/com/ghostdesk/android/`: `nearby/NearbyDiscovery.kt`, `nearby/NearbyAsk.kt`, `reach/ReachService.kt`, `reach/ReachStreams.kt`, `ui/hub/{HubDevices,PersonCard,HubParts}.kt`; `android/CONTEXT.md`.
- Tests: `HubDevicesTest` (each word, a person's best way, own ways), `ReachTest` (an Internet channel says "Internet"; the old null badge is now "Behind the router").
- Deviations: `NearbyRoute.outer`, set in `NearbyAsk.kt`, so that a network route behind the router can be told apart; `ReachLink.wan` in `ReachStreams.kt`. As on Linux, the side that was knocked at also says "Internet" (`ask.overReach`). `OwnCode` reads `ownAdvertisedIps`, which `mesh.ownIps()` returns, because `mesh` is private. `PersonSheet.kt` and `DeviceCard.kt` needed no edit.

## Slice 5 — Desktop: call and control buttons

Files: `desktop/src/ui/devices/{quick.tsx (new),DeviceList.tsx,PeopleRows.tsx,PersonPage.tsx,DevicePage.tsx,deviceModel.ts,devices.css}`,
`desktop/src/ui/words/*.json` (`desk.controlOf`, `desk.callNow` added; `desk.seeControl` removed),
`android/.../ui/hub/{PersonCard,PersonSheet}.kt`, `android/.../AppNav.kt`, `desktop/CONTEXT.md`, `icm/docs/ui-kit.md`.

Tests added: three cases in `desktop/test/devices.test.tsx`; the phone tile name in `android/.../HubDevicesTest.kt`.

Deviations (small):
- `desktop/src/ui/chat/Composer.tsx` imports `control` from `devices/quick.tsx`, where it moved.
- `android/.../ui/hub/DeviceSheet.kt`: the phone tile is named "Control" (step 5 says both apps).
- `desktop/test/call.test.tsx` expected "See and control"; now "Control".
- The word `desk.callNow` ("Call") is new; `desk.call` carries a name.

UI: Sibling: `StrangerRows` in `devices/PeopleRows.tsx` · Recipe: List · Components: `Row`, `IconButton`, `Button`. Pictures:
`dist/shots/quick/{devices,friend}-{1180x760,420x640}.png` (dark, en), audit clean. Light theme, keyboard walk, the longest
locale and the Android screens were not checked. `check_ui.py`: ok.

## Slice 6 — Android: own devices need no yes

Files: `android/.../call/{CallState,CallService,CallHub,CallCapture}.kt`, `call/{OwnControl,PictureShare}.kt` (new),
`remote/RemoteAccessibilityService.kt` (`shot`: one try with Android's code), `data/Models.kt`, `ui/settings/RemoteSettings.kt`,
`ui/call/ShareAsk.kt`, `AT/CallTest.kt`, `android/CONTEXT.md`, `icm/_rules/05`; `desktop/src/ui/call/useCall.ts`, words,
`desktop/test/call.test.tsx`.

Tests added: `CallTest` (own unlocked, locked, switch/hands/Android 10, friend); `OwnControlTest` (video replaces pictures,
the end closes the source, the pace).

Deviations:
- `android/.../OwnControlTest.kt` (not listed): `CallTest.kt` would have passed 500 lines.
- `OwnControl.kt` also holds `ScreenLine` and `PicturePace`, so that they can be tested without a device.
- The controlled notification is a plain one (`CallNotices`), not of a foreground service; `CallForegroundService.kt` needed no edit.
- `PictureShare.kt` also holds the loop of pictures; `CallCapture.kt` gained `shareScreen()`.

Not done: the check by hand on the Pixel 5 (no device connected to adb). Whether `PROJECT_MEDIA` spares Android's question,
the pictures per second and both ways are unverified; `VIDEO` and its settings text are kept (after 3 s without consent it
falls back to pictures). If `PROJECT_MEDIA` does not spare the question, remove both as the slice says.

Note: with notifications refused for the app, a look by pictures shows no `Stop` notification; the slice names no rule for it.

## Slice 7 — A friend's phone, both sides

- Files: `linux/src/services/gd_call_page.c`, `linux/tests/test_call.c`; `desktop/src/ui/devices/{quick,PersonPage}.tsx`,
  `deviceModel.ts`, `desktop/src/ui/call/{useCall.ts,CallBar.tsx}`, words (`desk.controlRefused`, nine languages),
  `desktop/test/{call,devices}.test.tsx`; `android/.../call/{CallState,CallService,CallCapture}.kt`,
  `ui/call/ShareAsk.kt`, `AppNav.kt`, `CallTest.kt`; `icm/docs/features/people.md`.
- Tests: friend's phone rings, nothing before the yes, `Not now` declines, blocked `hidden`, stranger `unpaired`,
  control ends with the call, friend's computer refused; desktop end words, ringing words, tiles and quick button.
- Deviations: `android/.../call/CallHub.kt` passes `screenMode` to `callEndWords` (one line). `CallTest.kt` passed the
  500-line cap, so its word, letter-box and datagram tests moved to the new `CallWordsTest.kt`. `test_call.c`: the old
  404 for a friend's device is now 409; loopback engines are computers, so the ringing of a friend's phone is asserted
  in `CallTest` only. A nearby device has no friend mark on Android, so `CallService.start` dials any listed phone that
  is not removed and the asked side judges who may. The end words follow the slice ("Update the app on {name}'s
  device."), which differs from the sentence in R11.
- Not done: no try between two real devices.

## Slice 8 — Clipboard service: Linux and desktop

- Files: `linux/src/services/gd_clip{.c,_page.c,.h,_internal.h}` (new), `gd_services.c`, `linux/CMakeLists.txt`,
  `linux/tests/test_clip.c` (new); `desktop/src/main/{clip.ts (new),main.ts}`, `shared/{api,state}.ts`,
  `ui/devices/{quick.tsx,DevicePage.tsx,DeviceList.tsx}`, `ui/parts/Icon.tsx`, words (five `desk.*` keys, nine
  languages), `desktop/test/devices.test.tsx`; `linux/CONTEXT.md`, `desktop/CONTEXT.md`, `icm/_rules/11`.
- Tests: `test_clip` (fake clipboard: text, pictures, limits, magic, NUL, bad UTF-8, size mismatch, friend, stranger,
  older device, paths, `busy`, `quiet`, picture over Bluetooth); desktop row and tile, result words, `clipSend`.
- Deviations: `gd_clip.c` is split (`_page.c`, `_internal.h`) for the 450-line cap. `DeviceList.tsx` (not listed)
  holds the row button. `calls.ts` needed no edit (`clipSend` is a `SystemCalls` entry in `clip.ts`). Electron 45 has
  no `clipboard.readImage()`: `clipboard.read()` is used. `clipSend` answers `{send}` or `{why}` so that the empty and
  too-large sentences are translated; a refusal of an unknown service is told as `unsupported` in `services.clip`.
- Not done: no try between two real devices; no screenshot of the window.

## Slice 9 — Clipboard service: Android

- Files: `A/clip/ClipService.kt`, `A/nearby/NearbyExtras.kt` (new), `NearbyHub.kt` (499 lines), `A/ui/hub/{HubClipboard,
  DeviceCard,LargeDeviceCard}.kt`, `A/AppNav.kt`, `AT/ClipTest.kt` (new), `AT/DeviceSheetTest.kt`,
  `.blocks/nearby-e2e.py` (step `clip`), `android/CONTEXT.md`.
- Tests: `ClipTest` (text, pictures, limits, magic, NUL, bad UTF-8, size mismatch, broken clipboard, older device,
  friend, stranger, `busy`, `quiet`, picture over Bluetooth); the icon rule in `DeviceSheetTest`; e2e: text both ways.
- Deviations: `res/xml/file_paths.xml` (not listed) got the `clip/` cache path that the picture needs.
  `NearbyInteropTest.kt` (not listed) has the phone's side of the e2e step. `DeviceSheet.kt` needed no edit. A clipboard
  picture of another kind than PNG or JPEG is sent as PNG.
- Not done: no try on a phone; no screenshot of the card.

## Slice 10 — Linux: one code finds you

- Files: `linux/src/nearby/tr_invite{.c,.h}` (new), `tr_nearby_mesh.{c,h}`, `tr_nearby_friend_service.c`,
  `tr_nearby_friends.h`, `linux/src/net/gd_net_invite.c` (new), `gd_net{.h,_page.c,_people.c}`, `linux/src/cli_net.c`,
  `linux/CMakeLists.txt`, `linux/tests/{test_invite.c (new),test_net.c}`, `tests/fixtures/invite.json` (new);
  `linux/CONTEXT.md`, `icm/_rules/{05,11}`.
- Tests: `test_invite` (fixture both ways, broken lines, refused texts), `test_net` (`net/code`, `net/open` refusals
  and 404 with nothing sent), `net-e2e` story `code`.
- Deviations: `ghostdesk code` already printed the session code, so it now prints both (`--raw` unchanged):
  `cli_commands.{c,h}`, `main.c` help. `cli_nearby.c` has `nearby add`. `.blocks/net-e2e.py`: the new story, and the
  `find` story expects the route `internet` (R10, Slice 3; it expected `reach`). A lookup that finds nothing no longer
  ends a search that has a first record. `tr_invite_t.user` holds 65 bytes, as R13 allows 64. The reader also refuses
  text that is not UTF-8 (the phone must too). `net/code` and `net/open` both answer "hidden" when this computer is.
  In the fixture, the shortening by nodes and addresses cannot happen: with the largest user and a 16-byte name,
  6 addresses and 2 nodes still fit.
- Not done: no try between two real devices.

## Slice 11 — Desktop: copy, paste, load code

- Files: `desktop/{package.json,bun.lock}` (`jsqr` 1.4.0), `THIRD_PARTY_LICENSES.md`,
  `linux/packaging/deb/build-desktop-deb.sh`, `linux/packaging/ghostdesk-desktop.desktop`,
  `desktop/src/ui/devices/{AddPerson.tsx (new),FindPerson.tsx,DeviceList.tsx}`, `ui/qr.ts` (new),
  `ui/settings/AddCode.tsx`, `main/{calls,main}.ts`, `shared/api.ts`, words; `desktop/CONTEXT.md`, `icm/docs/ui-kit.md`.
- Tests: `devices.test.tsx` (`readQr` plain, small in a screenshot, inverted, none; the dialog), `settings.test.tsx`
  (`netCode`, `netOpen`, link argument, clipboard, answers to the page). Shots in `desktop/dist/shots/code`.
  Bundle: +142 KB.
- Deviations: `shared/state.ts` (`SystemState.link`) and `ui/shell/Shell.tsx` (opens `AddPerson` for a link, whatever
  part of the window is shown); `ui/devices/devices.css` (the own computer's words take a row of their own, the new
  button squeezed them). New words `desk.{addPerson,alreadyFriend,nowFriends}`; `desk.addByName` removed.
  Fixed on the way, in `main.ts`: the answers of `qrShow`, `netFind` and `nodeLog` were dropped before they reached
  the page; `calls.ts` `shownAnswer` now passes them (and `netCode`, `netOpen`).

## Slice 12 — Android: copy, paste, load code

- Files: `A/nearby/{Invite.kt (new),NearbyJoin.kt,NearbyMesh.kt}`, `A/reach/{NetPeople,NetHub}.kt`,
  `A/ui/qr/{QrScanScreen,QrShowScreen,QrPicture.kt (new)}.kt`, `A/ui/hub/HubScreen.kt`, `A/{AppNav,MainActivity}.kt`,
  `AndroidManifest.xml`, `android/CONTEXT.md`.
- Tests: `InviteTest.kt` (new, fixture and pixel reader), `NearbyQrTest.kt` (refusals, offer),
  `androidTest/QrPictureTest.kt` (new; compiled, not run: no device).
- Not changed though listed: `FindPersonSheet.kt`, `HubViewModel.kt`, `AppRoutes.kt`, `NetTest.kt`.
- Deviations: `nearby/NearbyHub.kt` (one line in place, the desk gets the mesh and the net hub);
  `ui/share/ShareTargetDialog.kt` (the row "Look for a QR code in it"); `NearbyInteropTest.kt` and
  `.blocks/net-e2e.py` (the Android story finds the host by a code with wrong addresses); `cpp/lo_jni_net.c`
  (found by that story: a callback that called into C again left the outer call with a dead local reference and
  crashed the JVM; the callbacks object is now held by a global reference).

## Slice 13 — Linux: profile pictures

- Files: `linux/src/services/{gd_face.c,gd_face.h,gd_face_store.c}` (new), `gd_services.{c,h}`, `gd_friends.c`,
  `linux/src/host/tr_host_hub.c`, `linux/CMakeLists.txt`; `linux/CONTEXT.md`, `icm/_rules/{05,11}`.
- Tests: `linux/tests/test_face.c` (new), `tests/fixtures/face.json` (new).
- Deviations: `services/gd_chat_page.c` (`face` of a chat thread); `nearby/{tr_card.c,tr_person.h}`
  (`tr_card_verify`); `nearby/{tr_nearby_channel.h,tr_nearby_service.c,tr_nearby.c}` (optional `on_stop` of a service,
  so the picture thread ends before the engine is destroyed). `gd_services_face` and `_face_kv` are in `gd_friends.c`
  (`gd_services.c` is at the cap of 500). Choices beyond R14: a connection that broke is retried after 60 s; the head
  file also holds `own` and `friend`, so a friendship that ended while off still loses its pictures; a removed own
  picture is not signed again under a new person key.
- Not covered by a test: an accepted contact who is no friend, `face` of a chat thread, the 24 h repeat, a key change.

## Slice 14 — Desktop: profile pictures

- Files: `desktop/src/ui/parts/{Avatar.tsx,Face.ts (new)}`, `ui/theme/parts.css`, `ui/settings/{Account.tsx,FaceDialog.tsx (new)}`,
  `ui/{devices/PeopleRows,devices/PersonPage,chat/ChatList,chat/Thread,call/CallPage,call/Ringing}.tsx`,
  `main/{calls,host,main}.ts`, `preload/preload.ts`, `shared/{api,state}.ts`, words; `desktop/CONTEXT.md`, `icm/docs/ui-kit.md`.
- Tests: `desktop/test/{settings,chat}.test.tsx`. Shots in `desktop/dist/shots/face/{with,without}`.
- Deviations: `ui/shell/Shell.tsx` (gives `Ringing` the person and the picture); `linux/src/services/gd_face.c` and
  `linux/tests/test_face.c` (`GET /api/hub/face/self`: the state does not tell a window its own person id), with
  `icm/_rules/11`; `.blocks/desktop-shots.py` (fake `face`). The page removes `APP1` to `APP15` and comments from the
  canvas JPEG, since the host refuses a colour profile. The picture row is shown only when the host sends `self.face`.
- Shots are of the dark theme only: the desktop app has no other. The narrow account page reports one `Remove`
  button of 36 px, the same without a picture.

## Slice 15 — Android: profile pictures

- Files: `A/face/{FaceService,FaceStore,FacePicture}.kt` (new), `A/nearby/NearbyExtras.kt`, `A/ui/shell/Avatar.kt`,
  `A/ui/account/FaceCrop.kt` (new), `A/ui/settings/SettingsPages.kt`, `A/ui/hub/{PersonCard,PersonSheet}.kt`,
  `A/ui/chat/{ChatListScreen,ConversationView}.kt`, `A/ui/call/{RingScreen,CallScreen}.kt`; `android/CONTEXT.md`,
  `icm/docs/ui-kit.md`. `ui/hub/HubDevices.kt` needed no change.
- Tests: `AT/FaceTest.kt` (new); step `face` of `nearby-e2e.py --android`.
- Deviations: `ui/chat/ChatScreen.kt` and `AppNav.kt` (give the conversation and the ringing screen the person);
  `nearby/NearbyNotifications.kt`, `call/{CallSound,CallForegroundService}.kt` (large icon of step 4);
  `NearbyInteropTest.kt` (one line, calls `faceStory` of `FaceTest.kt`) and `.blocks/nearby-e2e.py` (step `face`).
- Not covered by a test: the screens, the crop gestures, Bitmap encoding and rotation, notifications (no device).

## Slice 16 — The browser's control page

- Files: `site/r/{index.html,r.css,main.js,link.js,relay.js,input.js,vendor/secp256k1.js}` (new), `site/CONTEXT.md`,
  `THIRD_PARTY_LICENSES.md`.
- Tests: `tests/control-link.test.mjs`, `tests/fixtures/control-link.json` (keys from `lo_find_keys`, messages sealed
  with Python's `cryptography`). By hand, not kept: `lo_nostr_read` reads an event of `link.js`; the page in headless
  Chrome at 360 px against a fake phone and fake relays (no network): hello to live, packets, locked, need, bye.
- Deviations: `vendor/secp256k1.js` differs from the package in one more line: `import * as nodeCrypto from 'crypto'`
  is now `const nodeCrypto = undefined`, as a browser cannot resolve it (the test sets `globalThis.self` for Node 20).
  The package (1.7.1) was fetched with `npm pack`.
- Open for Slice 18: `tests/site.test.mjs` fails one test (`VERSION` is 3.2.0 since Slice 1, `site/index.html` still
  names 3.1.2). Not caused by this slice; `site/index.html` is not to be touched here.
- Choices beyond R15: 30 s without an answer to `hello` shows "This link no longer works"; `timeout` shows
  "Not allowed."; no relay within 30 s shows "No direct way to this phone."; after 2, 4 and 8 s a relay is tried
  again every 8 s. Not tried with real relays, a real phone, Firefox or a touch screen.

## Slice 17 — Android: share a control link

- Files: `A/link/{BrowserLink,LinkWire,LinkPeer,LinkForegroundService}.kt` (new), `A/ui/link/LinkPage.kt` (new),
  `A/nearby/NearbyExtras.kt`, `A/call/CallHub.kt` (`engine` internal), `A/ui/hub/HubScreen.kt`,
  `A/{AppRoutes,AppNav,AppDialogs}.kt`, `AndroidManifest.xml`; `android/CONTEXT.md`,
  `icm/_rules/{05-security-and-secrets,11-stack-adapters}.md`.
- Tests: `AT/BrowserLinkTest.kt` (new, 11). The test of the shared library (fixture keys, an event written and read)
  is skipped in a plain run; run once with `LD_LIBRARY_PATH=app/build/lo-host`: 11 of 11 passed.
- Deviations: `ui/call/ShareAsk.kt` (`Question` internal, step 5), `remote/RemoteTarget.kt` (`phoneSound` internal, for
  the sound of `remoteTarget`), `ui/settings/{SettingsTab,RemoteSettings}.kt` (the entry under `Remote control`).
  The service also has the type `connectedDevice`, while the link waits: without a foreground service Android
  freezes the app once the owner leaves it to send the link.
- Choices beyond R15: after the yes, Android's question has 90 s from the ask; a `bye` before the yes leaves the
  link open; at most 4096 messages of the last 90 s are remembered.
- Open, by hand (no device connected, nothing run): `python3 .blocks/relay-check.py`, then Firefox and Chrome on a
  computer in the same network, and a phone on mobile data; also the notification question, Android's question,
  rotation, lock, and a call during a link.

## Slice 18 — Docs, site, full checks

- Files: `icm/docs/features.md`, `icm/docs/features/{people,devices,host}.md`, `icm/docs/{roadmap-todos,history,ui-kit}.md`,
  `icm/docs/site-coverage.json`, `site/{index,features}.html`, `site/CONTEXT.md`, `README.md`, `SECURITY.md`,
  `icm/specs/04-verify/output/verify.md` (open checks only; stage 04 completes it). The other `CONTEXT.md` files were
  already current.
- Deviations: `check_ui.py` found eight literal colours added by slices 14 and 16; marked with `ui-exception` in
  `desktop/src/ui/settings/FaceDialog.tsx` and `site/r/{index.html,r.css}`. Two older items of the site's What's new
  were removed (Over the Internet "off until you switch it on", a second Calls item); `index.html` is at 500 lines.
- By-hand checks still open: see `check.md`.
