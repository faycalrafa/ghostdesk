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
