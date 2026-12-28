# Changes — reach-and-calls

## Slice 1 — Version, contracts document, shared library

Files changed: `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts`,
`icm/docs/{reach.md,nearby-services.md,CONTEXT.md}`, `shared/{CMakeLists.txt,CONTEXT.md}`,
`shared/reach/{lo_reach.h,lo_seal.c,lo_trace.c,lo_find.c}`, `shared/third_party/` (Monocypher, KCP,
libsecp256k1, README.md), `android/app/src/main/cpp/{CMakeLists.txt,lo_jni.c}`,
`android/app/src/main/java/com/ghostdesk/android/reach/ReachNative.kt`, `.github/workflows/{ci,release}.yml`,
`icm/_rules/11-stack-adapters.md`, `.blocks/{reach-vectors.py,INDEX.md}`, `.gitignore`.

Tests added: `linux/tests/test_reach_find.c`, `tests/fixtures/reach-find.json`.

Deviations:
- libsecp256k1's own `CMakeLists.txt` needs its `cmake/` folder, which the plan does not copy. The file is kept
  unchanged but not run: `shared/CMakeLists.txt` compiles the three source files, with small tables
  (`ECMULT_WINDOW_SIZE=6`, 22 KiB signing table). Test-vector files are left out with the tests.
- `externalNativeBuild.cmake.version = "3.31.6"` is set as well, else Gradle asks for another CMake.
- `.gitignore` gets `android/app/.cxx/`.
- `lo_seal` and `lo_open` refuse empty plain text, so 0 always means failure.
- `ReachNative.wipe` fills the Kotlin array; it needs no native call.

## Slice 2 — Linux: search on every interface

Files changed: `linux/src/nearby/tr_nearby_{discovery,beacon,scan}.c`, `tr_nearby_{beacon,scan}.h` (new),
`tr_nearby_devices.c`, `tr_nearby_mesh.{c,h}`, `tr_nearby.{c,h}`, `linux/src/cli_nearby.c`,
`linux/src/host/tr_host_nearby.c`, `linux/CMakeLists.txt`, `linux/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`,
`linux/tests/test_host_nearby.c`.

Tests added: `linux/tests/test_nearby_beacon.c`.

Deviations:
- `tests/test_host_nearby.c` fakes the engine, so it got two empty fakes for the new calls.
- The mesh also accepts loopback hints and answers while loopback is the only network, and no longer stops
  when there is no own network; without this neither the beacon nor the search could list anything there.
- Test hook `tr_nearby_test_discovery()` keeps the new test on 127.0.0.1 and picks the port of the search.
  "An entry of another net is dropped" is tested on the pure filter `tr_nearby_discovery_wants()`.
- `tr_nearby_scan_now` and `tr_nearby_search_json` (builds `search`, so the host file stays under 500 lines)
  are declared in `tr_nearby_scan.h`.
- `beacon` and `mdns` count addresses heard since the network came up; `search` those of the last search.
- `ghostdesk nearby scan` waits the full 6 s.

## Slice 3 — Android: search on every interface

Files: `android/app/src/main/java/com/ghostdesk/android/nearby/{NearbyBeacon,NearbyScan,NearbySubnets}.kt` (new), `nearby/{NearbyDiscovery,NearbyMesh,NearbyHub}.kt`, `android/CONTEXT.md`.

Tests added: `android/app/src/test/java/com/ghostdesk/android/NearbyBeaconTest.kt` (4).

Deviations:
- `NearbyHub.kt` (not listed): one line, passing `mesh::onNetworkChanged` to `NearbyDiscovery`.
- `NearbyScan.run` takes the own `Inet4Address` instead of a `NearbySubnet`, whose address is private in `NearbyGuard.kt` (not to be touched).
- The beacon also compares its interfaces every 20 s, because the network callback does not report an own hotspot.
- `nearbyInterfaces()` leaves out interfaces that carry only mobile data, which covers the cellular rule for beacon and scan.

## Slice 4 — Linux: outer router, `reach` service

Files: `linux/src/nearby/tr_reach.{c,h}`, `tr_reach_stream.c`, `tr_reach_pass.c` (new),
`tr_nearby_{route,guard,discovery,devices,mesh,scan,send,receive,service,access,channel}` files, `tr_nearby.{c,h}`,
`linux/src/{tr_settings.c,tr_settings.h,cli_nearby.c}`, `linux/src/host/tr_host_nearby.c`,
`linux/src/services/gd_services.{c,h}`, `linux/CMakeLists.txt`, `linux/CONTEXT.md`,
`icm/docs/{nearby-services.md,reach.md}`, R3 in `master-plan.md`.

Tests added: `linux/tests/test_reach.c`. Changed for the new limits and route: `test_bt_services.c`,
`test_nearby_nonip_routes.c`.

Deviations:
- R3 `args` and `accept` args get `"all":bool` (that side's `who` is `everyone`; absent: false). Without it a
  side cannot know whom it may list. Written into R3 here and in `reach.md`; Android (Slice 5) must send it.
- `tr_nearby_tls.c` is unchanged: `tr_nearby_send.c` calls `tr_reach_dial()` itself, as dialling needs the engine.
- Not listed but needed: `tr_nearby_service.c` and `tr_nearby_access.c` (a stream has no address),
  `tr_nearby_guard`/`_scan.h` (outer networks are kept in `struct tr_nearby_search`), `tr_nearby_mesh.h`,
  `tr_settings.{c,h}`, `gd_services.{c,h}` (`through` in the hub device), `cli_nearby.c`, and the two old tests.
- `tr_reach_run()` added: the service has its own thread, which also works without discovery.
- The list is sent and read in `tr_reach_pass.c`. `tr_reach.c` (414) and `tr_reach_stream.c` (434) are over the
  planned 300 and 380, under 450.
- A claim that could not be proved is tried again after 10 s.
- Towards an address behind the router our `hello` names no port, so that the other side does not list us at the
  router's address.
- `tr_settings.c` was condensed in places to stay at 500 lines; `nearbyOuter` is written only when false.
- Transfers still report `lan` for the route `reach`; devices report `reach`.

## Slice 5 — Android: outer router, `reach` service

Files: `android/.../reach/{ReachService,ReachStreams}.kt` (new), `nearby/{NearbyDiscovery,NearbyMesh,NearbyAsk,
NearbyTransfer,NearbyGuard,NearbySubnets,NearbyHub,NearbyServices,NearbyTailnet}.kt`, `data/Models.kt`,
`ui/hub/HubDevices.kt`, `android/CONTEXT.md`.

Tests added: `ReachTest.kt` (4). Changed for the new route and limits: `NearbyRoutesTest.kt`, `BtServicesTest.kt`.

Deviations:
- R3 `args` and `accept` args carry `"all":bool`, as Slice 4 wrote it; `node` is always false.
- Not listed but needed: `NearbyServices.kt` (16 services, 48 channels, 8 for each device, as Linux; an open
  `reach` channel alone does not count as busy, so it never keeps the app alive by itself) and
  `NearbyTailnet.kt` (`asSelf`: behind the router our `hello` names no port but keeps our own key).
- `NearbyListener.kt` is unchanged (`track` was enough). `ReachDial` and its holder are in `NearbyTransfer.kt`.
- A phone sends no `list`, as it passes nothing on; an `open` with `to` gets `limit`. Datagrams `0x81` are dropped.
- Streams need no pump thread: the writer itself waits for the window. `createReach`, `reachHello` and the
  channel wrapper are in `ReachStreams.kt`.
- `outerSubnets(routers, own)` takes the traced addresses; `NearbyHub` passes `ReachNative.traceOuter`.
- `NearbyRoute` got `through` (the name) beside `via`; a few blank lines left `NearbyHub.kt` to stay under 500.

## Slice 6 — Isolated network test `reach-e2e`

Files: `.blocks/{reach-e2e.py,reach_net.py}` (new), `.blocks/INDEX.md`, `.github/workflows/ci.yml`,
`linux/CMakeLists.txt` (option `GHOSTDESK_TEST_HOOKS`, default OFF), `linux/src/nearby/tr_nearby_guard.c`
(`GHOSTDESK_TEST_LAN_IF` in `tr_nearby_is_lan`, test builds only), `tests/CONTEXT.md`,
`icm/_rules/11-stack-adapters.md`, `icm/_tools/check_caps.py`.

Tests added: stories `two-nets`, `no-multicast`, `two-routers`, `hotspot`, and the control `one-net`.

Result against the installed 3.0.1 (`/usr/bin/ghostdesk` copied, `--fake-sysfs`): `one-net` passes; `two-nets`
("middle lists first, second"), `no-multicast` ("one lists two"), `two-routers` ("inner lists outer") and
`hotspot` ("laptop lists friend") fail, each by timeout. This proves the causes of findings F1. On the 3.1.0
test build all five pass, the four of the run in about 2 s. No fault in the product code of Slices 2 or 4 showed.

Deviations:
- `--fake-sysfs`: 3.0.1 has no test hook and would refuse every veth, failing for the wrong reason. The option
  mounts a made-up `/sys/class/net` in the test's own mount namespace, so that the old build sees hardware.
- `--stories` and `--log-dir` were added, and the control story `one-net`.
- `two-routers` also checks that the outer host's way to the inner one is `reach`.
- As root (the CI runner) the script uses `unshare -nm` without a user namespace, and CI runs it with `sudo`:
  Ubuntu 24.04 refuses user namespaces to others, and the run would be skipped.
- `check_caps.py` (not listed) skips `build-hooks`, as it does the other build folders.
- The CI step itself has not run yet.

## Slice 7 — Linux: friends are people

Files: `linux/src/nearby/tr_nearby_friends.{c,h}`, `tr_nearby_friends_file.c` and `tr_nearby_friend_service.c`
(new), `services/gd_friends.{c,h}` (new), `services/{gd_services,gd_sync_records}.c`, `cli_nearby.c`,
`linux/CMakeLists.txt`, `icm/docs/nearby-services.md`, `linux/CONTEXT.md`, and those under "Deviations".

Tests added: `test_nearby_friends` (version 1 to 2 with joining; request outlives a restart, accept, removed
device of a card, end; refuse, cancel, unasked `yes`; older peer is asked), `test_sync` (accepted on one own
device, friend on the other). `nearby-e2e --chat` passes; whole ctest but `test_mdns` 73/73.

Deviations (Android, Slice 8, does the same where it concerns the wire, the file or the rules):
- `remote` is **never taken from a `sync` record**: a friend who may control one computer must not get the others
  by itself. A record keeps the local value; a new entry has false. Joining two local entries still ORs it.
- Records go in their own `sync` message `{"t":"friends","list":[...]}` (R4 record form, `q` with
  `"of":"asked"|"asks"`, chunks of about 14 KB, no confirmation): all of them on each new channel and after each
  change. The sync "clock" that opens a channel is the chat's clock plus the friends' change counter.
- `ver` is `max(old + 1, now in seconds)`, so a change also beats an entry whose tombstone was forgotten.
  Gone entries stay, at most 128 slots in each list. `gone` requests and friends lose their card.
- The file has a fourth member `"tell":[{"op","id","person","at"}]`: what a device still has to be told ("yes",
  "no", "end"), one for each device of the person, for 30 days, tried again after 30 s. A refusal
  `invalid` or `unavailable` drops it. The friends file has its own reader (up to 1 MiB; cards exceed the 64 KiB
  of the other files).
- "Cancel" of a request is told as `end`; an `end` also removes the asker's waiting request.
- A `yes` is also let in from who is a friend already. A request answered `waiting` is stored in `asks` only then.
- Hub state: `code` of a friend or request is the entry's device code; `key` is the person id, else the device id.
- Notification of a request: the slot id is the first 16 characters of the key; wording is in
  `tr_nearby_notify_access.c` (not `_text.c` or `_notify.c`), with `gd_friends` owning its own notifier.
- Edits to files not listed: `tr_nearby_devices.c` (a friend by card; no list copy), `tr_nearby.h` (two
  comments), `gd_chat.c` (frees the list's cards), `gd_sync.c`, `gd_sync_internal.h`, `tr_nearby_notify_access.c`,
  `.blocks/nearby_e2e_chat.py` (accepts from `asked`; the laptop is a friend too, through `sync`),
  `tests/{test_host_hub,test_host_nearby}.c` (fakes), `tests/{test_chat.c,test_chat_sides.h}` (friends are stored
  with a card; a friend's other device is a friend's).
- Over the planned budgets, under the caps: store 440 lines (260), file 317 (300).
- The `--android` story of `nearby-e2e` may still wait for a `friend` prompt: Slice 8 must check it.

Open gap in R4 (not solved here): a stored card is only replaced by a friend op, so a device that a friend pairs
later is not counted until one comes (`card` is asked only for entries without a card). A daily `card` exchange
for every friend would close it, on both systems.

Seen while testing: the host takes at most 3 connections from one address at once, and chat does not retry a
failed open until a device changes. Tests where all sides are 127.0.0.1 failed now and then while cards were
being exchanged; with friends stored with cards they passed 12 times in a row.

## Slice 8 — Android: friends are people

Files: `android/.../nearby/NearbyFriends.kt`, `NearbyFriendService.kt` (new), `NearbyHub.kt`,
`NearbyNotifications.kt`, `chat/SyncService.kt`, `android/CONTEXT.md`, and those under "Deviations".

Daily card (main session's decision, closes the gap of Slice 7, on both systems): the `card` op goes once a day
to every friend in reach, to the friend's first listed device of the entry or its card. A card that came with a
friend op counts as today's exchange. Linux: `tr_nearby_friends.{c,h}`, `tr_nearby_friends_file.c`,
`tr_nearby_friend_service.c`.

Tests added: `NearbyFriendsTest` (request outlives a restart, accept, removed device of a card, end; refused,
cancelled, unasked `yes`; older version; daily card teaches a new device; version 1 to 2 with joining),
`SyncTest` (friends and requests on the other own device), `NearbyInteropTest` (ask, `waiting`, accept on the
host, both friends), `test_nearby_friends` (daily card).

Deviations:
- Edits to files not listed: `nearby/NearbyService.kt` (notification buttons `FRIEND_ACCEPT`/`FRIEND_REFUSE`,
  which start the process since a request outlives it), `chat/ChatHub.kt` (hands the store to `sync`; a removed
  device is no friend's), tests `ChatPeer.kt`, `NearbyInteropTest.kt`, `.blocks/nearby-e2e.py` (friend step).
- Before Android 12 `Accept` of a request only opens the app, as other requests do; the app's own screen for it
  comes with Slice 10.
- `NearbyHub` also has `cancelFriend`; each takes a person id or a device id.
- `NearbyFriends.kt` is over the planned budget (472 lines, 260), under 500.
- `test_nearby_beacon` aborted once in a full `ctest -j4` run and passed alone; the code it tests is unchanged.

## Fix — beacon test abort

`test_nearby_beacon` aborted when several ran at once. Both faults were in the test, not in the product.

- All runs shared the beacon port on 127.0.0.1, so they heard each other. With more than 8 engines at one
  address (`DEVICES_PER_ADDRESS`), a run's own peer could be left off the list and the wait timed out.
- `b` can hear `a` and introduce itself before `b` has sent its first beacon (100 ms after it starts), so both
  lists are full while `a` has heard none. Other runs' beacons hid this.

Fix: `tr_nearby_test_beacon_port` (test builds only) gives each run its own port, and the test waits for the
beacon instead of asserting it at once. Files: `linux/src/nearby/tr_nearby_beacon.{c,h}`,
`linux/tests/test_nearby_beacon.c`. Verified: 300 runs, 6 at a time, no failure; the 21 nearby, reach and mDNS
browse tests pass with `-j4`.

## Slice 9 — Desktop: people in the list

Files: `desktop/src/ui/devices/{deviceModel.ts,DeviceList.tsx,DevicePage.tsx,devices.css}`, `PeopleRows.tsx` and
`PersonPage.tsx` (new), `ui/{nav.ts,shell/Shell.tsx,parts/Icon.tsx}`, `shared/{api.ts,state.ts}`, `main/calls.ts`, the
nine `ui/words/*.json`, `test/{devices.test.tsx,sample-state.json}`, `desktop/CONTEXT.md`, `icm/docs/ui-kit.md`.

Tests added: `devices.test.tsx` (groups; two devices of one person in one row; named request buttons with a
60-character name; friend page, `old` sentence; `<username> · <state>` head and `nav.person`).

UI: Sibling: `devices/DeviceList.tsx`, `DevicePage.tsx` · Recipe: List, Detail · Components: `Row`, `Avatar`,
`IconButton`, `Badge`, `Card`, `SwitchRow`, `Menu`, `Dialog`, `Button`. Pictures: `dist/shots/people-steps/`
(the block's default step shows Chats, so the list, friend page, menu and dialog were stepped through too). The
desktop app has one theme. 200 % type was not tried.

Deviations:
- Also edited: `DevicePage.tsx` (head line of step 5), `shared/state.ts` (hub `friends`, `asked`, `asks`, device
  `person`, `ask`, `through`), `devices.css`, `sample-state.json` (people, so that pictures and tests have them).
- `nav.ts` has a field `person` for the friend page; `friendEnd` and `friendRemote` now send `key`.
- A stranger's row keeps opening the device page; its button stands beside the row (a button cannot hold one).
- A friend or stranger row shows what a device is doing now (sending, controls this computer) in place of its state.
- Card devices that the host does not list have no name and are not shown on the friend page. A request to somebody
  out of reach (`asks` without a device) is not listed until Slice 26.
- Strings not named by the slice: `desk.updateApp`; `desk.devicesOf` is the card title "Devices".
- `personAdd` has the drawing of the present `friend` icon.
- The request's text wraps to two lines; "Wants to be friends" was cut off beside two buttons.
- The stepped pictures report "Wake 90x36" on the wide window: the present Asleep row, not changed here.

## Slice 10 — Android: people in the list

Files: `android/.../ui/hub/{HubDevices,HubScreen,HubViewModel,StrangerSheet}.kt`, `PersonCard.kt` and `PersonSheet.kt`
(new), `AppNav.kt`, `ui/share/ShareTargetDialog.kt`, `ui/tv/TvHome.kt`, `android/CONTEXT.md`, and those under
"Deviations".

Tests added: `HubDevicesTest` (two devices of one person in one row, friend without a card; requests both ways with a
60-character name), `MainScreensTest` (`people`: the three buttons by name, take back; `deviceSheet` goes through the
friend's sheet).

UI: Sibling: `ui/hub/DeviceCard.kt`, `DeviceSheet.kt` · Recipe: List, Sheet · Components: `Avatar`, `AppSheet`,
`ActionTile`, `ActionRow`, `SettingSwitchRow`, `AlertDialog` with `dialogHairline()`. Pictures:
`dist/shots/android-people/`, `dist/shots/android-people-main/` (dark, light list, large type). TV was not tried.

Verification: gradle `BUILD SUCCESSFUL`; `android-shots` 0 failed. Also run `MainScreensTest`: 6 of 7 pass at 360dp
and large type pictures pass; `theApp` fails because the emulator finds real devices of the network, so the chat list
it expects to be empty is not (the chat list is unchanged). Two emulators at once make tests time out; run one.

Deviations:
- Edits to files not listed: `AppDialogs.kt` (passes chat to the stranger sheet, no second ask), `nearby/NearbyHub.kt`
  (one method `setFriendRemote`: the switch had nothing to call), `ui/hub/DeviceSheet.kt` (`EndFriendDialog` internal),
  `ui/settings/SettingRow.kt` (`subtitle` optional).
- A stranger that is a saved computer, or was removed by the owner, keeps its device card, which alone opens, edits or
  pairs it again.
- `StrangerSheet` has `Chat`, which the stranger's device sheet offered before; a phone has no "Ask to connect".
- `HubPerson` also has `friend`, `remote`, `through` and `old`. `HubGroup.items` stays as the group's devices.
- `PersonCard` draws its own dot and line: `StatusLine` takes a device. It shows no unread count.
- A username lookalike with no request stays under `My devices`, with its warning, as before.
- The question to remove a friend is the present one, so its button says "End friendship".

## Slice 11 — QR codes: host and desktop

Files: `linux/src/nearby/tr_nearby_qr.{c,h}` and `tr_nearby_receive_files.{c,h}` (new), `tr_nearby_wire.{c,h}`,
`tr_nearby_receive.c`, `tr_nearby_friend_service.c`, `linux/src/host/tr_host_nearby_pair.c`, `linux/CMakeLists.txt`,
`desktop/src/ui/parts/{QrCode,Icon}.tsx`, `desktop/src/ui/settings/{AddCode.tsx,Settings.tsx,settings.css}`,
`devices/DeviceList.tsx`, `main/calls.ts`, `shared/api.ts`, words (nine), `icm/docs/ui-kit.md`, `linux/CONTEXT.md`,
`desktop/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`.

Tests added: `linux/tests/test_nearby_qr.c` (store: once, wrong, 5 min, five wrong; `friend` with a token; `join`
without account, over Bluetooth, wrong, under `paired`), one case in `desktop/test/settings.test.tsx`.

UI: Sibling: `settings/DirectLink.tsx` · Recipe: Settings · Components: `Card`, `Tabs`, `Button`, `QrCode`.
Pictures: `dist/shots/desktop-qr/` (dark, narrow and wide; no light theme picture).

Verification: `cmake --build linux/build-full`, ctest `^test_(nearby|host_nearby)` 20/20; desktop types, 94 tests,
build ok; check_ui ok; check_caps 0 violations.

Deviations:
- The routes are in `tr_host_nearby_pair.c`, which holds the route table (`tr_host_nearby.c` is at its cap).
- `join` and the text of the code are in `tr_nearby_qr.c`; `tr_nearby.h` got the field `qr`.
- `qr-hide` takes `{"kind":"f"|"d"}`; `until` is Unix time in ms. `parts/Icon.tsx` got `qr`, `settings.css`
  two rules.
- `join` is let in also while only paired devices may ask (showing the code is leave enough), and it allows a
  removed device again. Refusals are `invalid`, or `limit` for a blocked address. Android must do both the same.
- `friend` with a token from a stranger stays refused `hidden` while only paired devices may ask (the service layer
  decides that before the token is seen). A wrong token is an ordinary request. Android: the same.
- `u` is the device name without an account. A text over 271 bytes (what `MiniQr` holds) gives up addresses but
  the first, then the end of `u`: Android's parser must take any number of addresses from 0 to 4, and an empty `u`.
- The page does not learn that a code was used; it keeps showing it until it ends.

## Slice 12 — QR codes: Android scan and show

Files: `android/.../nearby/{NearbyQr,NearbyJoin}.kt` and `ui/qr/{QrScanScreen,QrShowScreen}.kt` (new),
`nearby/{NearbyHub,NearbyReceive,NearbyFriendService}.kt`, `AppNav.kt`, `AppRoutes.kt`, `MainActivity.kt`,
`ui/hub/HubScreen.kt`, `ui/account/AccountScreen.kt`, `ui/settings/SettingsTab.kt`, `AndroidManifest.xml`,
`libs.versions.toml`, `app/build.gradle.kts`, `tests/fixtures/qr-add.json` (new), `linux/tests/test_nearby_qr.c`,
`shared/third_party/README.md`, `icm/docs/ui-kit.md`, `android/CONTEXT.md`.

Tests added: `NearbyQrTest` (5: host text both ways, strict refusals, once and 5 min, five wrong, `join` token);
`test_nearby_qr.c` compares the form of its text with the fixture.

UI: Sibling: `ui/account/AccountScreen.kt` · Recipe: Detail · Components: `PageBar`, `Segments`, `GhostState`,
`Button`, new `QrPicture`. **No pictures were taken and no screen was run on a device or emulator: the UI is not
verified.** Camera scanning, showing, the link question and `join` against a host need a phone.

Verification: the slice's Gradle tasks BUILD SUCCESSFUL, `NearbyQrTest` 5 tests 0 failures; `test_nearby_qr` 1/1.

Deviations:
- Serving `join` and `friend` with a token needs `NearbyHub`, `NearbyReceive` and `NearbyFriendService`, which the
  slice did not list. The desk (show, hide, add, join, waiting link) is `NearbyQrDesk` in `NearbyJoin.kt`.
- Gradle ran with `-Dorg.gradle.jvmargs=-Xmx4096m` on the command line: with the 2048m of `gradle.properties`
  lint and dex merging ran out of heap. No file was changed for this.
- On a TV the entry to show a code is a row in the settings, as the TV has no `+`.
- A link with `k=d`, and a text that is no code, only show a sentence.

## Slice 13 — Channels: Linux and desktop

Files: `linux/src/services/{gd_walkie.c,gd_walkie_judge.c (new),gd_walkie_channel.c,gd_walkie_page.c,gd_walkie_internal.h}`,
`linux/CMakeLists.txt`, `linux/tests/{test_walkie.c,test_walkie_cases.h (new)}`, `desktop/src/ui/walkie/{Lobby,Channel,Walkie}.tsx`,
`walkie.css`, `ui/devices/deviceModel.ts`, `ui/requests/Requests.tsx`, `ui/parts/Icon.tsx`,
`shared/{api.ts,state.ts,hub/walkie-model.js}`, `main/calls.ts`, words (nine), `desktop/test/walkie.test.tsx`,
`tests/hub-walkie.test.mjs`, `icm/docs/{nearby-services,ui-kit}.md`, `linux/CONTEXT.md`.

Tests added: `test_walkie` (stranger joins an open channel and its code is the owner's only; lock and unlock reach a
member; removed is asked for, refused and allowed; locked asks each time; `who` `paired` hides it; a `status`
without `locked`; the switch is on by default), three cases in `walkie.test.tsx`.

UI: Sibling: `walkie/Lobby.tsx` · Recipe: List · Components: `Row`, `SwitchRow`, `Dialog`, `Button`, `Icon`, `Card`.
Pictures: `dist/shots/desktop-channels/` (dark, narrow and wide; no light theme picture).

Deviations:
- The yes of the owner is not remembered for 10 s: the service layer judges again and lets in unless the answer is
  to turn away, so a second "ask the owner" asks nobody and there is no loop. Android's `NearbyServices` does the
  same, so Android needs no memory either.
- `lock` is also sent to a new member of a locked channel, as one who was invited has not heard of it. Android: same.
- The walkie state has `by` (callsign of the channel last asked to join) for "Waiting for {name}…" and
  "{name} did not let you in."; `{name}` is who opened the channel. `locked` of a joining channel comes from the
  `status` answer. Android: the same words.
- Switching off no longer leaves the channel. An `invite` is still turned away `off` while the switch is off. A
  saved `"on": false` counts as a choice. Android: the same.
- Files the slice did not list: `Walkie.tsx` (the off page was there; a narrow window also got Back), `state.ts`
  (types), `deviceModel.ts` and `Requests.tsx` (the words of the question), `Icon.tsx` (`lock`), `walkie.css` (the
  switch words wrap; the owner's card has the page margin).
- `test_walkie.c` was at its cap: the codec cases and the new ones are in `test_walkie_cases.h`.
- The words `desk.walkieOff` and `desk.turnOn` are removed, as nothing names them.

## Slice 14 — Channels: Android

Files (under `android/app/src/`): `main/java/com/ghostdesk/android/{walkie/{WalkieService,WalkieLine,WalkieJudge (new)}.kt,
ui/walkie/{WalkieLobby,WalkieChannelView,WalkieOptions,WalkieScreen}.kt,ui/nearby/PromptDialog.kt,data/Models.kt,
nearby/NearbyService.kt}`, `test/.../{WalkieTest,WalkieRoomTest (new)}.kt`, `androidTest/.../WalkieScreensTest.kt`,
`android/CONTEXT.md`.

Tests added: `WalkieTest` (stranger joins an open channel and its code is the owner's only; locked and removed are
asked for, refused and let in; lock and unlock reach a member; `who` `paired` on either side; an older `status`
without `locked`; the switch only turns invitations away and is on by default).

UI: Sibling: `ui/walkie/WalkieLobby.kt` · Recipe: List · Components: `SettingSwitchRow`, `SettingsCard`,
`AlertDialog`, `PromptDialog`.
Pictures: `dist/shots/android-channels/` (emulator, 360 dp and large type; sideways the owner's switch is reached by
scrolling; no picture of the join request).

Deviations:
- Same choices as Slice 13 (no memory of the owner's yes, `lock` to a new member of a locked channel, `by`,
  switching off does not leave the channel).
- Files the slice did not list: `WalkieScreen.kt` (the switch left the bar for the options sheet, words, lock),
  `NearbyService.kt` (the notification's `Turn off` leaves the channel too, as before), `WalkieRoomTest.kt` (the
  room and sound-buffer tests moved there, `WalkieTest.kt` went over 500 lines).
- `WalkieScreen.kt` looks for channels whatever the switch says; the radio marks on the hub still follow it.
- The notification of a request to join still says "wants to talk with you"; the dialog has the right words.

## Slice 15 — Linux: service `call`, signalling

Files: `linux/src/services/gd_call{.c,_serve.c,_page.c,_bridge.c,.h,_internal.h}` (new), `gd_services.{c,h}`,
`gd_walkie.h`, `gd_chat_{page,msg,deliver}.c`, `gd_chat_store.h`, `linux/src/nearby/{tr_reach.h,tr_reach_stream.c,
tr_reach_pass.c,tr_nearby_text.{c,h},tr_nearby_notify_access.c}`, `linux/CMakeLists.txt`, `linux/CONTEXT.md`,
`icm/_rules/11-stack-adapters.md`.

Tests added: `linux/tests/test_call.c`.

Hub (for Slice 16). `services.call`: `{"state":"idle"|"ringing_out"|"ringing_in"|"open","id","mode":"call",
"contact","name","device","incoming","since" (ms since 1970; 0 when idle),"media":{"mic","cam","screen","w","h"},
"theirs":{same},"why" (only when idle: of the last end),"ice":[] (servers, empty until the Internet slices),
"seq","signals":[{"n","type":"sdp","sdp":{"type":"offer"|"answer","sdp"}} | {"n","type":"ice","ice":{"c","mid","line"}}]}`.
Signals are the other side's, the last 64, oldest first, gone when the call ends; `n` never starts again.
`why`: `ended`, `declined`, `timeout`, `taken`, `busy`, `off`, `hidden`, `unpaired`, `old`, `connection`, or another
channel reason. Actions `POST /api/hub/call/<x>`: `start {contact}` (400, 404, 409 with a sentence), `take {}`,
`decline {}` (409 unless ringing in), `end {}` (always 200), `signal {sdp:{type,sdp}}` or `{ice:{c,mid,line}}`
(409 unless open), `media {mic,cam,screen,w?,h?}` (409 when idle; sent when open). The caller offers once `open`.
Chat messages of kind `call` carry `out`, `ms` (0: never opened), `why` and an English `text`.

Deviations (Android, Slice 17, does the same where it speaks to the wire or the store):
- `mode` `screen` is answered `unavailable` for own devices and `unpaired` for others: it comes with Slice 19.
- "bye" is the channel's own `bye` with its reason; `take` and `no` are JSON packets. The caller's other channels
  close with `taken`; the service is `fast_only`, quiet 0.
- A blocked person is also found by the verified card in `args`, whose id is the contact of a device the chat does
  not know yet. The caller ends ringing at 45 s, the asked side at 50 s.
- Datagram stream (R3, `0x81`): no new field. Its opener sends no data on it; the receiver, at the first datagram,
  closes what waits there for TLS and keeps the stream. Each side sends on the stream it opened, else on the other's,
  and opens one again (at most once a second) when it has none. It is shut when the call ends.
- The bridge takes datagrams from this computer's own addresses only; candidate
  `candidate:lo 1 udp 1 <ip> <port> typ host`, `mid` "0", `line` 0. It exists where that side's channel runs over
  `reach`; a side that dialled the other directly has none.
- Chat line: record kind `call` with `ms`, `why`; id = the call id twice (32 hex), so two own devices tell of one call
  once; `told` true, never sent to the other person, a peer's `call` becomes `text`. Texts `Call · N min`,
  `Missed call`, `Declined call`, `No answer`. A missed call counts as unread. Not logged: `taken`, and for the
  caller `old`, `off`, `hidden`, `unpaired`, `unreachable`, `identity`, `limit` (nothing rang).
- `call/start` also takes the id of a listed device that has no contact yet.
- `gd_call_serve.c` is a fourth source file (the line cap). `gd_walkie.h` keeps `gd_walkie_people_t` as a name of
  `gd_people_t`. Not listed but needed: the chat files for the line, `tr_reach_pass.c` and `tr_reach.h` for the
  datagrams, `tr_nearby_notify_access.c` for the buttons, `CMakeLists.txt`.
- On the Linux host "Answer" opens `/usr/bin/ghostdesk-desktop` when it was answered from the notification.

## Slice 16 — Desktop: the call

Files: `desktop/src/ui/call/{peer.ts,useCall.ts,CallPage.tsx,CallBar.tsx,Ringing.tsx,call.css}` (new),
`desktop/src/main/{window,calls,main}.ts`, `desktop/src/shared/{api,state}.ts`, `desktop/src/ui/{main.tsx,nav.ts}`,
`desktop/src/ui/chat/{Thread,Bubble,ChatList}.tsx`, `chat/TalkStrip.tsx` (deleted), `shell/Shell.tsx`,
`parts/Icon.tsx`, `walkie/walkie.css`, the nine `words/*.json`, `desktop/CONTEXT.md`, `icm/docs/ui-kit.md`,
`icm/_rules/05-security-and-secrets.md`, `.blocks/desktop-start.py` (`--call`, screen check).

Tests: `desktop/test/call.test.tsx`, `shots-call.json` (new); `walkie.test.tsx`, `host.test.ts`, `shots-talk.json`
(the live talk left them).

UI — Sibling: `screen/Picture.tsx`, `chat/Thread.tsx` · Recipe: Detail · Components: `PageHead`, `Avatar`,
`IconButton`, `Button`, `.linkBar`, the `.request` frame. Pictures: `dist/shots/call/`, `dist/shots/start.png`.

Deviations:
- Electron asks `display-capture` before it calls the screen handler: `mayUseMedia` allows it in the same state as
  `media`. With `media` alone no screen could be shared.
- Not listed but needed: `shared/state.ts` (types), `main.tsx` (stylesheet), `ChatList.tsx` (its row for a live
  talk became the way back to a call on a narrow window), `walkie.css` (dead styles of the strip).
- The window asks before closing by `beforeunload` and the kit's `Dialog`; the main process gives the page a user
  gesture when a call starts, because a call answered from the notification has none. The main process also ends
  the call when the window is gone without an answer (crash).
- "Silent when the system asks for no sound": the page cannot read such a wish; the ring tone follows the system's
  volume and mute.
- End words that the slice does not name: `off`, `hidden`, `unpaired`, `old` say "{name} cannot be called.".
- A line of a call shows no tick, reply, copy or reaction.
- Real sound and pictures between two computers were not tried: tests use a fake connection, and Electron off
  screen made the offer with three lines, H.264 first.

- `main/calls.ts` was 252 lines before the slice and is 280 now; it stays one closed list, under 500.

## Slice 17 — Android: the call

Files: `android/app/src/main/java/com/ghostdesk/android/call/{CallService,CallState,CallPeer,CallBridge,CallHub,CallSound,
CallForegroundService}.kt` and `ui/call/{CallScreen,CallParts,RingScreen}.kt` (new), `AppNav.kt`, `AppRoutes.kt`,
`AndroidManifest.xml`, `nearby/{NearbyHub,NearbyServices,NearbyGuard}.kt`, `reach/{ReachService,ReachStreams}.kt`,
`chat/{ChatHub,ChatMessage,ChatDelivery}.kt`, `ui/chat/{ChatScreen,ConversationView,ChatBubble,ChatListScreen,
ChatMessageSheet}.kt`, `ui/chat/TalkStrip.kt` (deleted), `libs.versions.toml`, `app/build.gradle.kts`,
`proguard-rules.pro`, `shared/third_party/README.md`, `android/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`,
`icm/docs/ui-kit.md`.

Tests: `CallTest.kt` (new, 5), `ChatScreensTest.kt` (call button and dialog; the live talk left it).
Debug APK: 28 941 427 bytes before, 63 961 429 after (+35.0 MB).

UI — Sibling: `ui/screen/PictureScreen.kt`, `ui/chat/ConversationView.kt` · Recipe: Detail · Components: `PageBar`,
`Avatar`, `IconButton`, `Button`, `AlertDialog`. Pictures: `dist/shots/android-call/` (chat bar with the call button and
"Calls from" dialog). **No picture of the call page, the ringing screen or the call bar, and no call was run on a device:
sound, camera and ringing are untried.**

Deviations:
- Not listed but needed: `reach/` (datagrams of kind `0x81`), `NearbyServices`/`NearbyGuard` (`overReach` of a request),
  `chat/` (the line of a call, its record with `ms` and `why`), `ChatListScreen` (its "Talk live" row is gone),
  `ChatMessageSheet` (`CallsDialog` in place of `TalkDialog`). `CallState.kt` and `CallSound.kt` are extra files (line cap).
- `CallRingActivity` (in `RingScreen.kt`) rings over the lock screen; `Decline` of the notification is `CallDeclineReceiver`.
- On a TV a ringing call is an `AlertDialog` over the app, without a notification.
- Without the microphone permission there is no foreground service (Android refuses the type): the muted call runs on
  screen. A projection type is only declared, for Slice 19.
- The disabled call button says "<name> cannot be reached now." to screen readers; on screen the present note stays.
- A headset that is connected keeps the sound of a call.
- `check_caps` reports `desktop/test/sample-state.json` (670 lines): this slice did not touch it; it was changed in the
  working tree while the slice ran.

## Slice 18 — Pointing on a shared screen

Files: `linux/src/services/gd_remote_wire.{c,h}`, `gd_remote.c`, `gd_remote_page.c`, `linux/src/input/tr_uinput_remote.{c,h}`,
`A/remote/{RemoteWire,RemoteTarget,RemoteAccessibilityService,FriendGuard}.kt`, `desktop/src/shared/hub/remote-wire.js`,
`icm/docs/nearby-services.md` (C5).

Tests: `tests/fixtures/remote-point.json` (8 packets); point cases in `test_remote_wire.c`, `RemoteWireTest.kt` (1),
`RemoteTargetTest.kt` (2), `tests/hub-remote.test.mjs` (1). No real uinput device was made and no gesture was run on a
phone: the pointer and the strokes are untried. `NearbyFriendsTest.aRequestOutlivesARestartIsAcceptedAndEnds` (not of
this slice) timed out in the first Gradle run and passed in the second.

Deviations:
- `gd_remote_page.c` (not listed): `gd_remote_droppable` now takes the payload, because only phase 0 is droppable.
- `FriendGuard.kt` (not listed): the new event is guarded as a button is.
- `gd_remote_area` and `gd_remote_area_map` are in `gd_remote_wire.{c,h}`, for Slice 19 to call.
- Android lifts a silent finger with a 1 s timer of its own, since nothing else runs when no packet comes. A lift,
  also a forced one (silence, guard, end), is an ordinary release where the finger is.
- The sending side does not keep the target's `point` in the hub state.

## Slice 19 — Screen and control in calls

Files: `linux/src/services/{gd_call.c,gd_call.h,gd_call_internal.h,gd_call_serve.c,gd_call_page.c,gd_remote.c,
gd_remote_internal.h,gd_services.c,gd_services.h}`; `desktop/src/ui/call/{AskScreen,SharedScreen}.tsx` (new),
`{CallPage.tsx,useCall.ts,call.css}`, `devices/{DevicePage.tsx,deviceModel.ts}`, `shell/Shell.tsx`, `web.ts`,
`main/{calls,main}.ts`, `shared/{api,state}.ts`, the nine `words/*.json`; `A/call/CallCapture.kt` (new),
`{CallService,CallState,CallHub,CallSound,CallForegroundService}.kt`, `ui/call/{SharedScreen,ShareAsk}.kt` (new),
`CallScreen.kt`, `ui/hub/{DeviceSheet,DeviceCard}.kt`, `remote/{RemoteTarget,RemoteSender}.kt`, `nearby/NearbyHub.kt`,
`AppNav.kt`, `AndroidManifest.xml`; `icm/docs/{nearby-services,ui-kit}.md`, the three `CONTEXT.md`.

Tests: `test_call.c` (grant, `stop`, end of sharing, end of call, a third device, a look), `CallTest.kt` (3 new:
grant, look, letter boxes), `RemoteTargetTest.kt` (1), `desktop/test/call.test.tsx` (3), `shots-call.json` (3 steps).

Hub. `call/start` takes `mode` `screen` (the id is an own device). Actions `call/ask {what}`, `call/say {what,yes}`,
`call/stop {what}`; `call/media` takes `area {x,y,w,h,tw,th}`. State adds `ask`, `asked`, `given`, `got`, `refused`, `stops`.

UI — Sibling: `screen/Picture.tsx`, `ui/screen/PictureScreen.kt` · Recipe: Detail, Dialog · Components: `Menu`,
`Dialog`, `Button`, `.linkBar`, `AlertDialog` with the guards of `PromptDialog`. Pictures (desktop):
Not kept in the tree; the `shared`, `asked`, `controlled` steps of `shots-call.json` were looked at, wide and
narrow, dark only. **No picture of a real shared screen and no Android picture; nothing was run between two devices:
screen capture, the projection service, control by touch and the display area are untried.**

Deviations:
- Not listed but needed: the files of both hosts that hold the wire and the grant (`gd_call_serve.c`,
  `gd_services.{c,h}`), `Shell.tsx`, `web.ts`, `shared/`, `RemoteSender.kt` (`point`), `NearbyHub.kt`, `AppNav.kt`,
  `DeviceCard.kt` (`onLive`), the manifest, `ui/call/ShareAsk.kt` (line cap).
- A look (mode `screen`) is taken by the desktop app as soon as it sees it ringing; if none does within 8 s the host
  ends it with `unavailable`. So the host need not know whether the app runs.
- The desktop shares through `getDisplayMedia`; whether the system asks first is the portal's choice, no restore token
  of the host's own session is used.
- On a look the asked device gives screen and control without a question of its own (a phone after Android's question,
  and with the accessibility service on). A look at a phone asks for control by itself once the picture is there.
- A look leaves no line in a chat.
- `PromptDialog` takes a request of the engine; the question of a call is its own `AlertDialog` with the same guards.
- The desktop finds the shared display by its size; two displays of one size are taken as the whole desktop.
- On Android, a keyboard sends typed characters and Enter, Backspace, Delete, Tab, Escape and the arrows; there is no
  button for the soft keyboard.

## Slice 20 — Linux: node store and service

Files: `linux/src/services/gd_node{.h,_internal.h,.c,_store.c,_log.c,_peers.c,_page.c,_done.c,_take.c,_tick.c}`
(new), `linux/src/cli_node.c` (new), `gd_services.c`, `nearby/tr_reach{.c,.h,_pass.c}`, `cli_commands.h`,
`main.c`, `linux/CMakeLists.txt`, `linux/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`.
Tests added: `linux/tests/test_node.c`, `test_node_raw.h`. No run between two computers.

For Slice 22 (hub):
- State `services.node`: `{"on":bool,"limit":50|200|1000 (MiB),"used":bytes,"jobs":int,"mine":int,
  "done":int,"nodes":[{"id","name","online"}],"log":[last 100, oldest first]}`. `mine`: held jobs of own
  devices or this computer; `done`: done records of the last 14 days.
- Log line: `{"at":ms,"ev","job"?:8 hex,"device"?:code,"why"?,"size"?}`; `ev`: `on`, `off`, `kept`,
  `delivered`, `done`, `expired` (`why` `full` or `cleared` when not by time), `refused` (`why` `full` or
  `limit`), `node`, `lost`, `passing` (`device`: who asked).
- `POST /api/hub/node/set {"on"?:bool,"limit"?:50|200|1000}`; `node/clear {}` (strangers' jobs only);
  `node/log {"before"?:ms}` -> `{"log":[up to 100]}`. CLI: `ghostdesk node on|off|status|log [--port N]`.

For Slice 21 (`gd_node.h`):
- `gd_services_node(services)`; it is made after the chat, so set the hooks once `gd_services_new` has made
  both. `gd_node_hooks(node, receive, kept, done, user)`, called without a lock.
  `receive(from, job, sealed, len)`: return true once taken (also a known or blocked one); the node then
  signs and sends `done`. Without a hook it answers `no`, `off`. `kept(job, node device)`;
  `done(job, receiver device)`, only for a job held or given here, so give waiting jobs again after a
  restart (a node that knows the done answers with it).
- `gd_node_give(node, job, to, count, till_s, sealed, len)` (R8 step 2; works with the switch off too; a
  node keeps it itself, else at most 64 wait in memory for up to 3 nodes). Sealing and `J` are Slice 21's;
  sealed at most 1 200 000 bytes (Android must use the same bound).
- Android: a node opens the `node` channel to devices (args `node:true`); one `put` at a time on each
  channel, in each direction, answered by `kept`, `no` or `done`.

Deviations:
- Not listed but needed: `gd_node_done.c`, `_take.c`, `_tick.c` (350-line cap), `test_node_raw.h`,
  `main.c` and `cli_commands.h` (the command is dispatched there; `cli_commands.c` is unchanged), and
  `tr_reach{.c,.h,_pass.c}`: `tr_reach_peers/_registry/_nodes/_passed` (who is a node, the registry in the
  `list`, a channel to a node found by `node`, the `passing` log line).
- `gd_node_store_open` also takes the time and a callback for expired jobs; `_find`, `_expire`, `_used`,
  `_rev`, `_done_list`, `_done_save` added.
- `limit` is in MiB, `used` in bytes. A job got from another node counts for that node as its giver.
- A sealed job is at most 1 200 000 bytes. A `get` is answered from nodes only.
- `have` sends a node newly met every job and the newest 600 `done`; later only what is new.
- A refused or unanswered delivery is tried again after 60 s.

## Slice 21 — Messages through nodes, both

Files: `linux/src/services/gd_mail.{c,h}`, `gd_chat_mail.c` (new), `gd_chat{.c,.h,_deliver.c,_internal.h}`,
`gd_services.c`, `gd_node{.c,.h,_take.c}`, `nearby/tr_person{.c,.h}`, `tr_person_file.c`, `tr_person_state.h`
(new), `linux/CMakeLists.txt`; `A/chat/{ChatMail,ChatMailSeal}.kt`, `A/nearby/NodeService.kt` (new),
`A/chat/{ChatDelivery,ChatService}.kt`, `A/nearby/{Person,PersonCard,NearbyHub}.kt`,
`A/ui/chat/{ChatBubble,ChatMessageSheet,ConversationView}.kt`; `tests/fixtures/mail.json`,
`.blocks/mail-vectors.py` (new), `.blocks/{reach-e2e.py,INDEX.md}`, `linux/CONTEXT.md`, `android/CONTEXT.md`.
Tests added: `linux/tests/test_mail.c`, `AT/MailTest.kt`, reach-e2e `node-mail`, `two-nodes`, `node-pass`.
No run on a phone or between two computers; the screen test `ChatScreensTest` was compiled, not run.

Deviations:
- A stranger's first message has no question to answer (there is no channel to ask over): it is kept and
  shown, with its notification, and the contact stays not accepted; writing back accepts, `Block` blocks.
  While only paired devices may ask, a stranger's job is taken and dropped.
- A job of a writer's given-up key is not taken (no `done`), so the writer's message keeps waiting.
- One tick has one name on Android, `Waiting on a node`, also when an own computer holds it, and the
  message's sheet says it. Desktop and web keep `On your computer` (their UI is not in this slice).
- Not listed but needed: `gd_services.c` starts `gd_chat_mail_start` once chat and node exist; `gd_chat.c`
  frees its state; `gd_chat.h` declares it; `gd_node_take.c` now says `{"t":"no","why":"limit"}` to a job
  for this computer that it does not take (before: nothing); `gd_node` gained a test hook;
  `tr_person_state.h` for the split; `PersonCard.kt` (ECDH); the three UI files.
- R8 step 3 (Nostr) is not here (later slice). A given job is given again after 6 hours.
- `reach-e2e`: `two-routers` still answered a friend request as before Slice 7 and failed; it now uses
  `asked`. The run's limit is 170 s, since a message waits 10 s before it goes to a node.

## Slice 22 — Desktop: node settings and log

Files: `desktop/src/ui/settings/{Node,NodeLog}.tsx` (new), `Settings.tsx`, `src/shared/{api,state}.ts`,
`src/main/calls.ts`, `src/ui/parts/Icon.tsx`, `src/ui/words/*.json`, `test/settings.test.tsx`,
`test/sample-state.json`, `desktop/CONTEXT.md`.
Tests added: two in `settings.test.tsx` (the page and its words; the three calls).

Sibling: `settings/Privacy.tsx` · Recipe: Settings · Components: `Card`, `SwitchRow`, `Choice`, `Row`, `Button`,
`Dialog`, `Sheet`, `.progress`. Pictures: `dist/shots/node/` (dark, 1180x760 and 420x640; no light pictures).

Deviations:
- `src/shared/state.ts` (not listed) holds the types `NodeState` and `NodeLine`.
- A `kept` line names who gave the message (that is what the host logs), so it reads "Keeping a message from
  {device}". Added words for `on`, `off`, the reasons of `expired` and lines without a device.
- Sizes are decimal as elsewhere in the window ("48 MB of 200 MB"); the bar uses the real MiB limit.
- The sheet loads older lines when its end comes into view; lines made while it is open are not added.

## Slice 23 — Shared: DHT, stream, Nostr events

Files: `shared/reach/{lo_bencode,lo_dht,lo_dht_nodes,lo_stun,lo_meet,lo_stream,lo_nostr,lo_record}.c`,
`lo_reach.h`, `lo_find.c`, `shared/CMakeLists.txt`, `shared/CONTEXT.md`, `linux/CMakeLists.txt`,
`.blocks/{net-fakes.py,relay-check.py,dht-check.py,INDEX.md}`, `tests/fixtures/nostr-events.json`,
`icm/docs/reach.md`, `findings.md` (F13, F14).
Tests added: `linux/tests/{test_reach_dht,test_reach_stream,test_reach_nostr}.c`.
Real network: relay-check ok (4 of 5 take both kinds); dht-check ok (put and read back). Android: the new C
files pass an NDK syntax check for arm64 and armv7; the APK was not built. No meeting between two real NATs.

Deviations:
- A mail event carries at most **45 KiB** of sealed job, not 48: two common relays refuse an event over 64 KiB
  (F13). The relay list of R6 stays; relay.damus.io answered 503 at every try. `reach.md` R6 and R8 say 45 KiB.
- Not listed but needed: the new files are built in `shared/CMakeLists.txt` and the tests in
  `linux/CMakeLists.txt`; `lo_find.c` gives out its SHA-256 as `lo_sha256`; the JSON reader and base64 live in
  `lo_record.c`, the object's input and tick in `lo_stun.c`, the internal types in `lo_reach.h`
  (`LO_REACH_INTERNAL`); `reach.md` changed for the limit.
- "One UDP socket" is a `send` callback plus `lo_net_input`; the caller reads the socket and resolves the
  names of the start and STUN servers. The device key is used through `sign` and `check` callbacks.
- A knock dated more than 90 s ahead is dropped too.
- A stream's datagram and keep-alive start with the inverted conv; a silent side is pinged every 2 s after
  17 s and answers, so that one lost keep-alive does not end a stream.
- `net-fakes.py --symmetric` only reports another port to each asker (STUN and the DHT `ip` field); it cannot
  block a direct packet on loopback. Slice 24 needs a NAT rule in its namespaces for that.

## Slice 24 — Linux: reached over the Internet

Files: `linux/src/net/gd_net{.c,.h,_page.c,_send.c,_link.c,_people.c,_ws.c}`, `linux/src/cli_net.c` (new);
`nearby/tr_reach{.c,.h,_pass.c,_stream.c}`, `services/gd_{services.c,services.h,chat_mail.c,chat.h,call_page.c,call.c,call_internal.h}`,
`cli_{commands.h,nearby.c}`, `main.c`, `linux/CMakeLists.txt`; `.blocks/{net-e2e.py,INDEX.md}`, `linux/CONTEXT.md`,
`icm/_rules/{05-security-and-secrets,11-stack-adapters}.md`, `icm/docs/reach.md`.

Tests added: `linux/tests/test_net.c` (off sends nothing, on does, off again within 1 s; relay addresses; refusals),
`.blocks/net-e2e.py` (`find`, `relay`, `node`, `off`). Fakes only; no real relay, DHT or STUN, no real routers,
no call between two desktop apps.

For Slice 26 (hub). State `services.net`: `{"on":bool,"state":"off"|"starting"|"ready"|"offline","relays":int,
"dht":bool,"nat":""|"open"|"steady"|"changing","relayList":[url]}` (`nat` "": not known). On without an account is
`offline`. `POST /api/hub/net/set {on?:bool, relays?:[url]}`: 200; 400 "This is not a relay address." or "Invalid
request."; an empty list means the usual ones. `POST /api/hub/net/find {user, code}` (16 hex, dashes or not; blocks
up to 18 s): 200 `{"found":{"id","name","user"}}`; 404 "Nobody was found under this name and code. They must have
\"Reach me over the internet\" on."; 409 "Turn on \"Reach me over the internet\" first." or "Set a username and
passkey first."; 400 "Enter a username and a device code.". "Add as a friend" is the present `friend` `{id,op:"ask"}`;
it answers 409 while the device could not be met (routers that let nothing through). `services.call` gains
`"looking":bool` (show "Looking for {name}…" while true), `why` may be `noway`, and `ice` is
`[{"urls":"stun:…"},…]` while on.

Deviations (Android, Slice 25, does the same; the wire part is in `reach.md`, "R6 on the wire"):
- A node names itself first in its endpoint record's `node` list (`ep` empty). Without it nobody who never shared a
  network with a node learns that it is one.
- A kind 4455 content is `lo_seal` with the target's `seal` of `'J'` ‖ job id (64 hex) ‖ sealed job, or `'D'` ‖ one
  `done` object: the receiver needs the job id to open a job. Largest sealed job: 45 KiB − 106 bytes. `done` goes
  to the writer's devices only when none is in reach. The chat takes the job and makes the `done` itself
  (`gd_chat_mail.c`), not `gd_node_receive`.
- A message goes to the relays after 30 s without a `kept`, or after 10 s when no node has a channel; the knock for
  it starts at once.
- `call` actions and state as above; `noway` rang nowhere and makes no chat line. A call over a `reach` link sends
  its bridged datagrams inside the channel (reliable, in order), not as bare UDP; a direct path is left to ICE.
- Both sides need an account. A knocker sends again every 4 s while unanswered and lists the device once `here`
  named it (after 6 s under the username). A link with a stranger gets and gives no `list`; one that a stranger
  opened is not listed until it is a friend. `who` `nobody`: nothing is published or answered.
- The switch, relays and last mail time are in `internet.json` (0600), not `settings.json`, whose writer keeps only
  the keys it knows.
- The test with symmetric routers uses `nft masquerade fully-random`, not `net-fakes --symmetric`. Only a build with
  test hooks reads `GHOSTDESK_TEST_NET` (servers), and then never uses the real relays; certificates by `SSL_CERT_FILE`.
- Without any relay a knock goes only as the DHT item, which is read every 60 s: a meeting then usually fails.
- Not listed but needed: the split into six files under `net/` (line cap), `tr_reach_pass.c`/`_stream.c`/`.h`
  (streams over the Internet; `tr_nearby_tls.c` unchanged), `gd_call.c`, `gd_call_internal.h`, `gd_chat.h`,
  `gd_services.h`, `cli_commands.h`, `cli_nearby.c`, `main.c`. `gd_net.c` is 413 lines.


## Slice 25 — Android: reached over the Internet

Files: `android/app/src/main/cpp/{lo_jni_net.c,lo_jni_net.h,lo_jni_wire.c}` (new), `CMakeLists.txt`;
`A/reach/{NetHub,NetHost,NetPeople,NetWire,NetSocket,RelayClient}.kt` (new), `reach/{ReachNative,ReachService}.kt`,
`chat/ChatMail.kt`, `call/{CallService,CallState,CallHub,CallPeer}.kt`, `data/Models.kt`,
`nearby/{NearbyHub,NearbyService,NodeService}.kt`, `proguard-rules.pro`, `AT/NetTest.kt` (new),
`AT/NearbyInteropTest.kt`, `.blocks/{net-e2e.py,INDEX.md,nearby-e2e.py,nearby_e2e_chat.py}`, `android/CONTEXT.md`.

Tests: `NetTest` (9: frames, `netPlan`, off means no thread, watch or relay, records, stream), interop `internet`
(`net-e2e.py --android`: off uses nothing, the host finds the phone and becomes its friend, off, the phone finds
the host). Fakes only. Not run on a phone. No test of the relay mail path on Android, of "looking"/`noway` in a
call, of STUN in a call or of the wake lock.

For Slice 26: `NearbyHub.net` (after `settings`): `state: StateFlow<NetState>` (`on`, `state`, `relays`, `dht`,
`nat`, `relayList`), `find(user, code) { found, why -> }` (another thread; `why` is the text to show); the switch
and list are `AppSettings.internet`, `internetRelays` (`netRelayUrl` checks one). "Add as a friend" is
`NearbyHub.addFriend` on the listed device. `CallState.looking` (show "Looking for {name}…"), `why` may be `noway`.

Deviations:
- Files not listed but needed: `lo_jni_wire.c`, `lo_jni_net.h`, `NetHost.kt`, `NetWire.kt` (line cap),
  `CMakeLists.txt` (also builds for the host, for the interop test), `call/{CallState,CallHub,CallPeer}.kt`,
  `NodeService.kt` (`doneOf`), `proguard-rules.pro` (names that C calls), the two nearby-e2e files (test count 3).
- `ReachService.kt` was already over 350 lines and is now about 390.
- `RelayClient` checks the certificate name with the default verifier of `HttpsURLConnection`, as planned.
- In the background on mobile data a knock still asks STUN once and then meets (the answer waits 1.5 s);
  STUN is otherwise asked in the background only before the publishing. A search by hand or a friend with a
  message is knocked without a DHT lookup there, so through the relays alone.
- A phone names no node of its own in its record, only nodes with an open `reach` channel.
- Mail through a relay is sent once for each message and process, as Linux.
- `internet-mail` (newest mail event) and `dht-nodes` are files in `noBackupFilesDir/nearby`.

## Slice 26 — Add by username, both apps

Files: `desktop/src/ui/{settings/Internet.tsx,devices/FindPerson.tsx}` (new), `ui/settings/{Settings.tsx,settings.css}`,
`ui/devices/{DeviceList.tsx,PeopleRows.tsx,deviceModel.ts}`, `ui/call/{CallBar.tsx,useCall.ts}`, `ui/words/*.json`,
`main/calls.ts`, `shared/{api.ts,state.ts}`, `desktop/CONTEXT.md`; `A/ui/hub/FindPersonSheet.kt`,
`A/ui/settings/InternetPage.kt` (new), `A/ui/hub/{HubDevices,HubScreen,HubViewModel}.kt`, `A/ui/settings/SettingsTab.kt`,
`A/ui/call/CallParts.kt`, `A/AppNav.kt`, `android/CONTEXT.md`.

Sibling: `settings/DirectLink.tsx`, `AccountDialog.tsx`; `DeviceSheet.kt` · Recipe: Settings, Dialog, Sheet ·
Components: `Card`, `SwitchRow`, `Row`, `Dialog`, `.field`; `AppSheet`, `SettingSwitchRow`, `Button`.

Tests: `desktop/test/settings.test.tsx` (Internet page, code groups, the two calls), `HubDevicesTest` (asked stands
under Friends, also out of reach; still nearby in the share dialog). Pictures: `dist/shots/internet/` (desktop only).
No Android picture, no run on a device, no search between two apps; dark theme only.

Deviations:
- Files not listed but needed: `PeopleRows.tsx`, `deviceModel.ts`, `state.ts`, `settings.css` (the relay field),
  `InternetPage.kt` (line cap; the plan named `SettingsPages.kt`), `SettingsTab.kt` (the group and its page are
  there), `HubDevices.kt`, `AppNav.kt` (opens the sheet). `calls.ts` of the plan is `main/calls.ts`.
- Every outgoing request stands under `Friends`, also one to somebody nearby: the state of the computers does not
  say whether a device is reached over the Internet.
- The desktop list has no add menu: "Add by username" is a second icon button beside the QR one.
- Also added, from the Slice 24 and 25 notes: "Looking for {name}…" on a call in both apps, and the words for
  `noway` in the desktop app.

## Slice 27 — Docs, site, full checks

Files: `icm/docs/{features.md,history.md,roadmap-todos.md,reach.md,site-coverage.json}`, `icm/docs/features/`
(new), `README.md`, `site/{index,features}.html`, `linux/CONTEXT.md`, `android/CONTEXT.md`,
`linux/src/input/tr_uinput_remote.{c,h}` (device name), `icm/specs/04-verify/output/verify.md`.

Tests added: none. All checks and their results are in `verify.md`.

Deviations:
- The feature catalog was split (500-line rule).
- Step 4 (hand test on phones) is left to a separate run; `verify.md` has an empty "Device tests" section.
- `test_nearby`, `test_nearby_tailnet` and `test_nearby_pairing` fail now and then under load; not fixed
  (the first two also on `main`).

## Fix — intermittent tests

Product faults (shared C, so the Android build has them too; no file under `android/` changed):
- Deadlock: `tr_nearby_friends_due` held the friends lock while asking whether a device is listed (engine lock), and
  the device list takes them the other way round. Accepting a friend request could freeze the whole host
  (`net-e2e`: no answer to the hub). The lookup now runs without the friends lock.
- Lost "yes": the asked side showed a friend request before the asker had stored it; a fast accept was turned away
  and never sent again. The request is now kept until the asker closes the channel.
- The asked side of a pairing told the other one "paired" before it showed that itself (`got 3/passkey, want 2/`).

Test faults:
- `test_nearby`: a raw peer of the main thread wrote to a closed connection (SIGPIPE). The library's threads still
  abort on it; the host ignores the signal.
- `test_nearby_tailnet`, `test_nearby_pairing`: B gives a connection's place back after the peer saw it close, so
  connections that follow at once were turned away; client ports of an earlier run made `connect()` wait 30 s;
  `pair_with` collided with the automatic pairing; records of the flood test were made within the 10 s that a
  sender has for its first message (new hook `tr_nearby_test_offer_wait`); a clock moved during a Tailscale read
  was lost; wall-clock bounds too tight.
- All three: runs side by side shared one loopback (ports, thousands of closed connections), so they now take one
  of their own (`own_network`, unprivileged namespaces; the machine's where not allowed).

Result: each of the three tests 100 runs, 6 at a time, no failure; `ctest` without `test_mdns` 80/80; `net-e2e` 5/5.

Files: `linux/src/nearby/tr_nearby{.c,.h,_channel.c,_channel.h,_devices.c,_friends.c,_friend_service.c,_pair_asked.c,
_receive.c,_tailnet.c}`, `linux/tests/test_nearby{.c,_friends.c,_hostile.c,_pairing.c,_pairing_util.c,_relay.c,
_tailnet.c,_util.c,_util.h}`.
