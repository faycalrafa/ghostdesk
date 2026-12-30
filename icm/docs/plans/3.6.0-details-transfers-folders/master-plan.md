# Master plan — Connection details, honest buttons, transfers that pause, clear folders, a quicker phone screen

- Run slug: `details-transfers-folders` (the archive folder becomes `icm/_archive/runs/YYYY-MM-DD-details-transfers-folders/`)
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: draft, waits for 3.5.0 (`relay-for-everything`). When that run is archived: move the three files to `icm/specs/`, read again the files of 3.5.0 that a slice names, and then ask for approval.

## Goal

Version 3.6.0: a page that says how each device is connected, actions that are dimmed with a reason when they cannot work, large files that pause, continue and survive restarts with one page for all transfers, a Folders page that a new user understands, and a phone's screen that uses what the phone can do.

## Inputs read

- `android/.../{ui/hub/{DeviceSheet,DeviceCard,PersonCard,PersonSheet,HubDevices},ui/chat/{ConversationView,ChatScreen,ChatMedia},ui/folders/*,ui/live/*,ui/shell/PageParts,AppNav,AppRoutes,chat/{ChatFetch,ChatBlobs,ChatPace},folders/*,nearby/{NearbyTransfer,NearbyReceive,NearbyStorage,NearbyServices,NearbyChannel,NearbyDiscovery},reach/{NetHub,NetHost,NetSocket},call/{CallCapture,CallPeer,CallService},live/LiveHub,remote/{RemoteAccessibilityService,RemoteTarget,FriendGuard,RemoteSender}}.kt`, `AndroidManifest.xml`
- `linux/src/{services/{gd_chat_fetch,gd_chat_blob,gd_chat_page,gd_chat_media,gd_call_page,gd_services}.c,net/{gd_dir.h,gd_dir_page.c,gd_dir_turn.h,gd_net_page.c},nearby/{tr_nearby_send,tr_nearby_receive,tr_nearby_receive_files,tr_nearby_wire}.c,nearby/{tr_nearby,tr_nearby_route}.h,transfer/tr_transfer.c}`
- `desktop/src/{ui/{devices/*,folders/{FolderList,Shares}.tsx,live/*,call/peer.ts,chat/{Media,Thread}.tsx,nav.ts},shared/state.ts,main/calls.ts}`
- `icm/docs/{reach,nearby-services,ui-kit}.md`, `icm/_rules/{02,07,08,11,15}-*.md`, `.blocks/fetch-e2e.py`

## How to read this plan

- Each executor reads `AGENTS.md`, its slice and the files the slice lists. Slice 1 writes the contracts R26 and R27; afterwards they are read-only.
- `A/` = `android/app/src/main/java/com/ghostdesk/android/`; `AT/` = `android/app/src/test/java/com/ghostdesk/android/`.
- Cap 500 lines. Full, so an edit there replaces lines or moves them out first: `gd_chat.c` (500), `gd_services.c` (500), `ChatService.kt` (500), `NearbyHub.kt` (495), `CallService.kt` (486), `NearbyDiscovery.kt` (485), `AppNav.kt` (460), `tr_nearby_send.c` (449), `FolderScreen.kt` (441). No new `cap-exception`.
- `LINUX_TEST` = `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'` → `100% tests passed`.
- `ANDROID_TEST` = `(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug)` → `BUILD SUCCESSFUL`.
- `DESKTOP_TEST` = `(cd desktop && bun install --frozen-lockfile && bun run types && bun test && bun run build)` → `0 fail`.
- `UI_CHECK` = `check_ui.py --base main` with the token files of `icm/_rules/11-stack-adapters.md` → `"ok": true`; then the pictures of `icm/_rules/15-ui-consistency.md` §7 with `.blocks/android-shots.py` or `.blocks/desktop-shots.py`, looked at.
- A new `.c` file goes into `TR_LINUX_SOURCES` in `linux/CMakeLists.txt` and into the test targets its slice names.
- Desktop strings: the slice gives key and English; the executor writes the eight other languages in the words those files already use and adds them with `.blocks/i18n-add.py`. Android strings are English in the Kotlin files.
- Never log a name, address, device code or file name. A service of the owner's data answers OWN and FRIEND only.
- Every slice ends with `python3 -I icm/_tools/check_caps.py` → `0 violations`. Rollback, unless a slice says otherwise: `git checkout -- <changed files>` and `git clean -f <new files>`.

## Before Slice 1

3.5.0 must be released (tag `v3.5.0` exists), because a run raises the version once and `tests/version.test.mjs` compares with the last tag. If `git tag --list v3.5.0` prints nothing: stop and say so.

## Slice checklist

**Part A — ground**
- [ ] Slice 1 — Version 3.6.0, contracts R26 and R27

**Part B — how a device is connected**
- [ ] Slice 2 — Linux: service `can`, ways, relay
- [ ] Slice 3 — Android: service `can` and ways
- [ ] Slice 4 — Android: page `Connection`, chat `Info`
- [ ] Slice 5 — Desktop: page `Connection`, chat `Info`

**Part C — what cannot be used**
- [ ] Slice 6 — Android: dimmed actions with reasons
- [ ] Slice 7 — Desktop: dimmed actions with reasons

**Part D — transfers**
- [ ] Slice 8 — Android: downloads pause and survive restarts
- [ ] Slice 9 — Linux: downloads pause and survive restarts
- [ ] Slice 10 — Android: `Send files` that goes on
- [ ] Slice 11 — Linux: `Send files` that goes on
- [ ] Slice 12 — Android: page `Transfers`
- [ ] Slice 13 — Desktop: page `Transfers`
- [ ] Slice 14 — Block `fetch-e2e`: pause, restart, send

**Part E — folders**
- [ ] Slice 15 — Android: who shares with me
- [ ] Slice 16 — Android: `My files`
- [ ] Slice 17 — Linux and desktop: the same words and rule

**Part F — the phone's screen**
- [ ] Slice 18 — Numbers in both viewers, first measurement
- [ ] Slice 19 — Sharper picture, lighter control, second measurement

**Part G — end**
- [ ] Slice 20 — Features, site, history, all checks

---

## Slice 1 — Version 3.6.0, contracts R26 and R27

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts` | edit | `3.5.0` → `3.6.0`; `versionCode` 30 → 31 |
| `icm/docs/reach.md` | edit | new `## R26`, `## R27` at the end |
| `site/index.html` | edit | `<section id="next" data-after="3.5.0">` before `#latest` |

**Edit instructions**

1. Change the four version places, nothing else in them.
2. Append to `reach.md`, word for word:

```markdown
## R26 — What a device can do now (service `can`)

- `args` `{"v":1}`; let in for OWN and FRIEND, STRANGER `unpaired`, blocked `hidden`. It is not `fast_only` and never asks the owner. `quiet` 15 s.
- `accept` args: `{"v":1,"app":"3.6.0","control":bool,"picture":bool,"live":bool,"busy":bool}`. `control`: `remote` would act now (a phone: Lightsout is on under Accessibility; a computer: pointer or keyboard can be made). `picture`: the service `screen` can take a picture. `live`: mode `screen` of R21 can be asked for. `busy`: a screen is shared already.
- `{"t":"ping","n":int}` → `{"t":"pong","n":int}`, at most 5 for each channel; others are ignored. The asker sends 3, 200 ms apart, takes the median, and closes with `ended`.
- An answer counts for 60 s. A device before 3.6 refuses with `unavailable`: then everything counts as possible. Neither side keeps or logs it.

## R27 — Transfers that pause and go on (extends R20 and the offer)

- **Chat downloads**: either side may close the channel with `paused`. The side that paused remembers it; the holder that paused refuses `fetch` with `paused`. A reader that is told `paused` keeps the part, shows who paused, and asks again only after 60 s, then every 60 s, or when its owner says so.
- **The part** of a download and what is wanted are kept on disk: message, contact, holder, name, size, bytes, last progress. After a start the reader goes on from the bytes that are really in the part. 7 days without progress end it.
- **`offer`** gets `"tid":16 hex`, random for each transfer, only towards devices of 3.6 or later (R26 `app`). The receiver keeps the part of a transfer with `tid`. `accept` then gets `"file":int,"at":int`: files before `file` are complete, and of `file` it has `at` bytes. The sender goes on from there. Without them: from the start.
- The same `tid` from the same device with the same names and sizes goes on without a question for 7 days after the first yes. Another list of files under a known `tid` is refused with `invalid`.
- A cut: the sender offers again after 2, 4, 8, 16, 32, then every 60 s, for 7 days. `{"type":"refuse","reason":"paused"}` or `{"type":"error","reason":"paused"}` from the receiver: the sender waits and offers again every 60 s. A sender that paused closes, and offers again when its owner says so.
- A file whose size or time of change is not what it was at the first offer: the sender ends the transfer with `changed`.
- **History**, on each device alone, 200 entries: `{"id","kind":"chat"|"send"|"folder","out":bool,"peer":device id,"name":first file,"count","size","done","state":"running"|"waiting"|"paused"|"done"|"failed"|"cancelled","by":"me"|"them"|"","why","at":ms,"end":ms,"where":string}`. It is not synchronised and not logged.
```

3. In `site/index.html` add the section with the markup that `git show e9d47af:site/index.html` has at `id="next"`, `data-after="3.5.0"`, with four items: `data-feature="nearby"`: "See how each device is connected."; `data-feature="chat"`: "Pause a large file and go on later, also after a restart."; `data-feature="folders"`: "Folders shows your own files and only those who share with you."; `data-feature="view-screen"`: "A phone's screen is sharper and quicker."

**Do not touch** — `#latest` and every download link of the site; R1 to R25.

**Verification** — `node --experimental-default-type=module --test tests/*.test.mjs` → `# fail 0`; `python3 -I icm/_tools/links.py` → `0 broken`.

**Line cap** — `site/index.html` ≤ 500. **Context Sync** — none; this slice is contracts.

---

## Slice 2 — Linux: service `can`, ways, relay

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_can.{c,h}` | create | `gd_can_new`, `gd_can_serve`, `gd_can_ask`, `gd_can_of` |
| `linux/src/services/gd_ways.{c,h}` | create | `gd_ways_json` |
| `linux/src/nearby/tr_nearby.h`, `tr_nearby_devices.c` | edit | `tr_nearby_ways()` |
| `linux/src/net/gd_net_link.c`, `gd_net.h` | edit | the link keeps the address of `met()`; `gd_net_way()` |
| `linux/src/services/gd_services.c` | edit | registers `can` as it does `screen`; `add_device` calls `gd_can_of` |
| `linux/src/services/gd_call_page.c` | edit | `gd_call_state`: `"relay"` |
| `linux/tests/test_can.c` | create | three cases below |

**Edit instructions**

1. `gd_can.c`: a service as R26, registered like `gd_screen` (weak symbols, so a build without it works). `control` is the condition under which `gd_remote` lets a device in and has an input device; `picture` that a still source is set (`gd_screen_source`); `live` is `gd_call_can_ring()`; `busy` that the `live` service is not idle.
2. `gd_can_ask(gd_can_t *, const char *device)`: opens the channel with `tr_nearby_channel_open`, sends 3 pings, stores `{app, control, picture, live, busy, rtt_ms, at_ms, old}` for the device in a table of `TR_NEARBY_DEVICES_MAX`. An answer younger than 60 s, or a running question, asks nothing. `unavailable` sets `old`.
3. `size_t tr_nearby_ways(tr_nearby_t *, const char *id, tr_nearby_way_t out[TR_NEARBY_ROUTES])`; `tr_nearby_way_t` = `{int kind; char ip[46]; uint16_t port; char via[33]; char through[64]; int64_t seen_ms;}`, in the order in which routes are tried. For Bluetooth `ip` is empty.
4. `bool gd_net_way(gd_net_t *, const char *id, char addr[32], int64_t *since_ms)`: the address found by `met()` of a living link with this device.
5. Page action `POST /api/hub/can/look {"id"}` calls `gd_can_ask` and answers 200, or 404 `This device is not in reach.` State of the service `can`: `{"devices":[{"id","app","control","picture","live","busy","old","rtt","at","ways":[{"kind","addr","through","code","since"}]}]}` only for devices looked at in the last 60 s; `gd_ways_json` writes `ways`; for a `reach` way over the Internet `addr` comes from `gd_net_way`.
6. `gd_call_state`: `"relay":[{"addr"}]`: the `ip:port` of each TURN server that is offered, so that the page can name it. The way of the link is there since 3.5.0 (`services.net`: `way`, `relay`); `gd_ways_json` adds `"relay":"udp"|"443"|""` and the relay's id to a `reach` way.
7. Tests with two hosts as in `test_call.c`: own and friend are answered and a stranger gets `unpaired`; a second look within 60 s sends nothing; a host without `can` gives `old` true.

**Do not touch** — who may open `remote`, `screen`, `call`; the TURN credentials (they are not put anywhere new).

**Verification** — `LINUX_TEST`; `ctest --test-dir linux/build-full -R '^test_can$'` → 1 passed.

**Line cap** — `gd_can.c` ~260, `gd_ways.c` ~90; `gd_services.c` is full: move `there()` and `listed()` to `gd_ways.c` first. Layers: `gd_ways` may import `nearby/` and `net/`, not a service.
**Context Sync** — `linux/CONTEXT.md`: one line for the two modules.

---

## Slice 3 — Android: service `can` and ways

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/nearby/CanService.kt` | create | `CanService`, `CanAnswer`, `canArgs` |
| `A/nearby/NearbyWays.kt` | create | `Way`, `waysOf` |
| `A/nearby/{NearbyServices,NearbyChannel}.kt` | edit | `NearbyChannel.route: NearbyRoute?`, set in `open()` where `overBt` is learnt |
| `A/reach/{NetSocket,NetHub}.kt` | edit | `NetLink.found`, `NetHub.way(id)` |
| `A/nearby/NearbyHub.kt` | edit | `can`, registered beside `RemoteLinks` |
| `AT/CanTest.kt` | create | five cases below |

**Edit instructions**

1. `data class CanAnswer(val app: String, val control: Boolean, val picture: Boolean, val live: Boolean, val busy: Boolean, val rttMs: Int?, val atMs: Long, val old: Boolean = false)`; an unknown or `old` device counts every ability as true.
2. `CanService(hands: () -> Boolean, sharing: () -> Boolean, version: String, clock)` serves R26: `control` and `picture` = `hands()`; `live` = true; `busy` = `sharing()` (a call that shares its screen, or a live session that is not idle).
3. `fun look(device: NearbyDevice)`: as Slice 2 item 2; `val answers: StateFlow<Map<String, CanAnswer>>`. The answers are dropped when the device leaves the list. The last channel's `route` and `peerAddress` are kept with the answer.
4. `NetLink.found: ByteArray?` set in `NetLinks.met`; `NetHub.way(id): Pair<String, Long>?` through `onThread`, as `ip:port` and `madeMs`.
5. `data class Way(val kind: NearbyRouteKind, val words: String, val address: String, val through: String, val code: String, val current: Boolean)`; `waysOf(device, answer, net)` uses the words of `wayName` in `HubDevices.kt` (made `internal`), the address `ip:port`, `Bluetooth` without an address; `current` is the route of the answer, else the first.
6. Tests: own and friend answered, stranger not; `control` false without hands; 60 s; an older peer gives `old`; `waysOf` for LAN, Tailscale, through a node, Internet and Bluetooth.

**Do not touch** — `RemoteTarget.judge`, the order of routes.

**Verification** — `ANDROID_TEST`; `AT/CanTest` runs 5.

**Line cap** — `CanService.kt` ~170, `NearbyWays.kt` ~90. `NearbyHub.kt` (495): fold the registration into the statement that registers `RemoteLinks`, at most 3 lines more. **Context Sync** — `android/CONTEXT.md`: `nearby/`.

---

## Slice 4 — Android: page `Connection`, chat `Info`

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/ui/hub/ConnectionPage.kt` | create | `ConnectionPage`, `ConnectionView`, `connectionText` |
| `A/ui/hub/ConnectionWords.kt` | create | `ConnectionFacts`, `connectionFacts`, `messageWay` |
| `A/AppRoutes.kt`, `A/AppNav.kt` | edit | `FeatureRoutes.CONNECTION`; `HubActions.onConnection` |
| `A/ui/hub/{DeviceCard,LargeDeviceCard,DeviceSheet,PersonCard}.kt` | edit | long press; row `Connection` |
| `A/ui/chat/{ConversationView,ChatScreen}.kt` | edit | `ConversationActions.info`; menu item `Info` |
| `AT/{HubDevicesTest,DeviceSheetTest}.kt`, `android/app/src/androidTest/java/com/ghostdesk/android/Screens.kt` | edit | facts, row, pictures |

**Edit instructions**

1. `connectionFacts(device: NearbyDevice?, ways: List<Way>, answer: CanAnswer?, net: NetState, nodes: List<String>, own: List<String>): ConnectionFacts` is pure. `messageWay`: in reach → `Straight to this device`; else, with a node in reach → `Kept on {name} until they are back`; else, with `net.relays > 0` → `Through {n} Nostr relays, up to 45 KB each`; else → `Wait on this phone until they are back`.
2. The page asks `NearbyHub.can.look` on opening and every 60 s while it is shown, and follows `NearbyHub.devices`, `can.answers` and `net.state`.
3. A long press on `DeviceCard` and `LargeDeviceCard` calls `actions.onConnection`; its label for screen readers becomes `Connection`. `PersonCard` uses `combinedClickable`; its long press opens the page of the first item with a `device`, else of the first item; without an item there is no long press.
4. `deviceRows` starts with `SheetAction("Connection", Icons.Outlined.Info)`.
5. The chat menu starts with `Info`. It opens `CONNECTION` with `c:` + contact id. For a contact the page shows `Messages` with `messageWay` first, then one group for each of the person's devices.
6. Copy: `connectionText(facts)`, one `Label: value` a line.

**UI**

- Sibling: `A/ui/settings/InternetPage.kt` · Recipe: Detail with the Settings frame · Components: `PageBar` with one `IconButton` (`Icons.Outlined.ContentCopy`, `Copy`), `SettingsCard` with `CardLine`, `RowLine`, `GhostState` when nothing is known.
- Groups and strings: `Now` (`Connected by`, `Their address`, `This phone's address`, `Passed on by`, `Answers in`, `Connected since`, `Lightsout version`), `Other ways` (one line each), `When away` (`Messages`), `Server` (`In use`: `{id} · {region}` or `None`; `Relay for this device`: `Not needed`, `{id} over UDP`, `{id} over port 443`; for an own server `Used this month`: `{used} of {limit}`), from `MasterState` and `NetRelay` of 3.5.0; while a call or live screen with this device runs, `Sound and pictures`: `Direct` or `Through a relay at {address}`, from the selected candidate pair of `CallPeer.stats()`.
- Not in reach: `Now` has one line: the text that `blockedWhy` (Slice 6) gives, so that both say the same; until Slice 6 is there, `Not in reach. Only messages go through.` Unknown values are left out, not shown as a dash.
- Addresses in `CodeTextStyle.ltr()`; everything can be selected (`SelectionContainer`).

**Do not touch** — a tap on a card; `hubStatus`.

**Verification** — `ANDROID_TEST`; `UI_CHECK` with pictures `connection-lan`, `connection-internet`, `connection-relay`, `connection-443`, `connection-node`, `connection-away`, `connection-chat`, at 360dp, at 200 % type, light and dark.

**Line cap** — `ConnectionPage.kt` ~220, `ConnectionWords.kt` ~120. `AppNav.kt` (460) ≤ 475. **Context Sync** — `icm/docs/ui-kit.md`: long press opens `Connection`.

---

## Slice 5 — Desktop: page `Connection`, chat `Info`

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `desktop/src/ui/devices/Connection.tsx`, `connectionModel.ts` | create | `Connection`, `connectionRows`, `connectionText` |
| `desktop/src/ui/devices/DevicePage.tsx`, `desktop/src/ui/nav.ts` | edit | `DeviceView` gets `'connection'`; the `Menu` of the head for every device |
| `desktop/src/ui/chat/Thread.tsx` | edit | menu item `Info` |
| `desktop/src/shared/{state,api}.ts`, `desktop/src/main/calls.ts` | edit | `Can`, `canLook`, `relay` |
| `desktop/src/ui/call/{peer,useCall}.ts`, `desktop/src/ui/live/useLive.ts` | edit | `mediaPath(report)` |
| `desktop/src/ui/words/*.json`, `desktop/test/devices.test.tsx` | edit | strings, tests |

**Edit instructions**

1. `mediaPath(report): { relay: string } | 'direct' | null`: the `transport` stat's `selectedCandidatePairId`, its `local-candidate` and `remote-candidate`; `candidateType` `relay` on either side gives `{ relay: '<ip>:<port>' }`.
2. `connectionRows(device, can, net, calls)` returns groups of `[label, value]`, as Slice 4, plus `Server`: `In use` = `{id} · {region} · {url}` from `services.net.directory.source`; for `state` `none` or `off`: `None`; `Relay for this device` as Slice 4; `Message nodes` and `Relays` as counts of `directory.caches` and `directory.relays`; the measured `rtt` of the first of each.
3. A right click on a row of the device list opens the page too; the visible way is the menu item `Connection`, first in the menu.
4. While the page is shown `canLook` is called on opening and every 60 s.

**UI** — Sibling: `settings/Directory.tsx` · Recipe: Detail · Components: `PageHead`, `Menu`, `Card`, `Row`, `Button kind="quiet"` for `Copy`. Strings: `desk.connection` = "Connection", `desk.connectedBy` = "Connected by", `desk.theirAddress` = "Their address", `desk.myAddress` = "This computer's address", `desk.passedOnBy` = "Passed on by", `desk.answersIn` = "Answers in", `desk.connectedSince` = "Connected since", `desk.otherWays` = "Other ways", `desk.messagesGo` = "Messages", `desk.serverInUse` = "Server in use", `desk.relayForDevice` = "Relay for this device", `desk.relayNotNeeded` = "Not needed", `desk.mediaPath` = "Sound and pictures", `desk.mediaDirect` = "Direct", `desk.mediaRelay` = "Through a relay at {address}", `desk.awayOnlyMessages` = "Not in reach. Only messages go through.", `desk.chatInfo` = "Info".

**Do not touch** — `QuickControl`, `QuickCall`.

**Verification** — `DESKTOP_TEST` with new tests for LAN, node, Internet, away, relay; `UI_CHECK` at 1180x760 and 420x640, also in German.

**Line cap** — `Connection.tsx` ~150, `connectionModel.ts` ~130. **Context Sync** — `desktop/CONTEXT.md`.

---

## Slice 6 — Android: dimmed actions with reasons

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/ui/hub/Blocked.kt` | create | `Feature`, `blockedWhy` |
| `A/ui/hub/DeviceSheet.kt` | edit | `SheetAction.blocked: String?`, `ActionTile`, `ActionRow`, `deviceTiles` |
| `A/ui/hub/PersonSheet.kt`, `A/ui/chat/{ChatMessageSheet,ChatScreen,ConversationView}.kt`, `A/AppNav.kt` | edit | hand reasons on |
| `AT/{BlockedTest,DeviceSheetTest}.kt` | create, edit | table below |

**Edit instructions**

1. `enum class Feature { PICTURE, CONTROL, LIVE, REMOTE, CHAT, SEND, FOLDERS, SOUND, CAST, CALL }`; `blockedWhy(feature, name, computer: Boolean, device: NearbyDevice?, answer: CanAnswer?, sharing: Boolean, reach: Reach): String?`; `Reach` = `NORMAL`, `NO_RELAY` (the device answered a knock in the last 2 min, `NetLink.answered`, and no link came to be), `MONTH` (the same, and the relay refused with `month` or `server`). The first that applies:

| Condition | Features | Text |
|---|---|---|
| `device == null`, `MONTH` | all but `CHAT` | `The relay's traffic for this month is used up. Only messages reach {name} until {date}.` |
| `device == null`, `NO_RELAY` | all but `CHAT` | `{name} is there, but no direct way and no relay works now. Only messages go through.` |
| `device == null` | all but `CHAT` | `{name} is away. Messages wait until they are back.` |
| only Bluetooth routes, `wifi direct` off | `PICTURE, CONTROL, LIVE, SOUND, CAST, CALL` | `{name} is only reached by Bluetooth. This needs Wi-Fi or the internet.` |
| answer not `old`, `control` false, a phone | `CONTROL, REMOTE` | `{name} has not allowed control. Lightsout must be on under Accessibility there.` |
| answer not `old`, `picture` false, a phone | `PICTURE` | `{name} has not allowed pictures. Lightsout must be on under Accessibility there.` |
| answer not `old`, `busy` | `LIVE, CONTROL` of a phone | `A screen of {name} is shared already.` |

2. `HubActions` keeps its callbacks also for a device not in reach (`onLive`, `onRemote` and the others are null only when they never apply), so that an action does not vanish.
3. A tile or row with `blocked` is drawn at 0.4 alpha, stays focusable, has `stateDescription = blocked` and `disabled()` semantics, and on a tap shows a `Toast` (short) with the text. The sheet stays open.
4. The sheets call `can.look` on opening. While no answer has come nothing is dimmed for `control` or `picture`; when one comes the tile changes in place.
5. The chat: the call button and `Ask to control`, `Ask to see`, `Open their folders` use the same function; `asks` therefore lists all three for a friend, also when away.

**UI** — Sibling: `ui/hub/DeviceSheet.kt` · Recipe: Sheet · Components: `ActionTile`, `ActionRow` with the optional parameter; kit row changed: "`blocked`: dimmed, says why in a toast".

**Do not touch** — what the services themselves refuse: the check on the other device stays.

**Verification** — `ANDROID_TEST`; `BlockedTest` covers each line of the table and `old`; `UI_CHECK` with `sheet-away`, `sheet-no-accessibility`, `chat-attach-away`.

**Line cap** — `Blocked.kt` ~80. **Context Sync** — `icm/docs/ui-kit.md`.

---

## Slice 7 — Desktop: dimmed actions with reasons

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `desktop/src/ui/devices/blocked.ts` | create | `blockedWhy` |
| `desktop/src/ui/devices/{deviceModel.ts,DevicePage.tsx,quick.tsx,PersonPage.tsx}` | edit | `ActionTile.why` in place of `enabled` |
| `desktop/src/ui/parts/Button.tsx`, `desktop/src/ui/theme/parts.css`, `desktop/src/ui/devices/devices.css` | edit | optional `why` |
| `desktop/src/ui/chat/Thread.tsx`, `desktop/src/ui/words/*.json`, `desktop/test/devices.test.tsx` | edit | call button, strings, tests |

**Edit instructions**

1. The table of Slice 6 with the keys `desk.whyMonth`, `desk.whyNoRelay`, `desk.whyAway`, `desk.whyBluetooth`, `desk.whyControl`, `desk.whyPicture`, `desk.whyBusy` and the same English texts.
2. An element with `why` gets `aria-disabled="true"`, `title={why}`, no `disabled` attribute, the opacity of `:disabled`, and `onClick` = `say(why)`. `.button[aria-disabled='true']` has no hover and no press movement.
3. `DevicePage` calls `canLook` on opening and every 60 s.

**UI** — Sibling: `devices/DevicePage.tsx` · Recipe: Detail · Components: `.actionTile`, `Button`, `IconButton`, `say()`.

**Do not touch** — `disabled` where nothing has to be explained (a form that is not complete).

**Verification** — `DESKTOP_TEST` with a test for each reason and that a click calls no action; `UI_CHECK`.

**Line cap** — `blocked.ts` ~60. **Context Sync** — `icm/docs/ui-kit.md`: `why`.

---

## Slice 8 — Android: downloads pause and survive restarts

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/chat/ChatFetchStore.kt` | create | `fetches.json` |
| `A/nearby/{NearbyReceive,NearbyStorage}.kt` | edit | `NearbyStore.reopen(location, at)`, `Saver.keep()` |
| `A/chat/ChatFetch.kt` | split and edit | serving moves to `A/chat/ChatFetchServe.kt`; `pause`, `resume`, `by` |
| `A/chat/ChatBlobs.kt` | edit | `Job.state: StateFlow` with bytes and speed; `pause(message)` |
| `A/ui/chat/ChatMedia.kt` | edit | `fetchLine`, `FileRow` buttons |
| `AT/{ChatMediaTest,ChatPeer}.kt` | edit | tests below |

**Edit instructions**

1. `Saver.keep(): String` closes the stream and leaves the unfinished file; it returns its location. `NearbyStore.reopen(location, at): Saver?` opens it again, cuts it to `at` bytes, and is null when it is gone or shorter than `at`. MediaStore: the entry stays `IS_PENDING`, opened with `openFileDescriptor(uri, "rw")`; before Android 10: the `.part` file.
2. `ChatFetchStore`: `{"v":1,"list":[{"message","contact","holder","name","size","done","location","by","at"}]}`, written with `chatReplace` when a fetch begins, pauses, ends, and every 5 s while bytes come. A damaged file is dropped. Entries older than 7 days are discarded with their part.
3. On start each entry becomes a waiting fetch, or a paused one when `by` is `me`. `reopen` returning null sets `done` 0 and shows `Started again` for that row.
4. `pause(message)`: channel closed with `paused`, `by = "me"`, `keep()`. `resume(message)`: `by = ""`, `tryMs` now. Closed with, or refused for, `paused`: `by = "them"`, next try after 60 s. `stop` stays: it discards.
5. The holder: `ChatBlobs.pause(message)` closes with `paused` and refuses `fetch` of this message with `paused` until `resume`; the set lives in `offers.json` as `"paused":true`.
6. `FileRow`: while running `Pause`, while paused by me `Continue` (`Icons.Outlined.PlayArrow`), a long press or the message sheet has `Cancel download`. For the sender the row shows `{done} of {size} · {speed}/s` and `Pause`.
7. Words: `Paused at {done}`, `{name} paused this`, `Started again`, and the present ones.
8. Tests: a cut service object made anew from the same folder goes on from the bytes kept; pause and continue from each side; 7 days; a part that is gone starts at 0; a changed size ends with `missing`.

**Do not touch** — pacing (`ChatPace`), receipts, the 1 MiB limit for files inside messages.

**Verification** — `ANDROID_TEST`.

**Line cap** — `ChatFetch.kt` ≤ 330, `ChatFetchServe.kt` ~70, `ChatFetchStore.kt` ~110. **Context Sync** — `android/CONTEXT.md`: `chat/`.

---

## Slice 9 — Linux: downloads pause and survive restarts

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_chat_fetch_store.c` | create | `gd_chat_fetch_load`, `gd_chat_fetch_save` |
| `linux/src/transfer/tr_transfer.c`, `tr_transfer_internal.h` | edit | `tr_transfer_keep_upload`, `tr_transfer_reopen_upload` |
| `linux/src/services/{gd_chat_fetch,gd_chat_blob,gd_chat_page}.c`, `gd_chat_internal.h` | edit | `by`; actions `fetch-pause`, `fetch-go`, `send-pause`, `send-go`; state `sends` |
| `desktop/src/{shared/state.ts,main/calls.ts,ui/chat/Media.tsx}`, words | edit | buttons |
| `linux/tests/test_chat_media.c`, `desktop/test/chat.test.tsx` | edit | tests |

**Edit instructions**

1. `tr_transfer_keep_upload(h)` closes the descriptor and leaves `temp_path`; `tr_transfer_reopen_upload(t, temp_path, leaf, at, out)` accepts only a path inside the downloads folder whose name begins with `.ghostdesk.part.`, opens it with `O_NOFOLLOW`, checks a regular file of at least `at` bytes, cuts it to `at`.
2. `chat/fetches.json` (0600) with the fields of Slice 8 item 2, written with `tr_settings_write_atomic_0600`; the same times and the same 7 days. Shutdown calls `keep` in place of `abort`.
3. Behaviour as Slice 8 items 3 to 5. `fetches[]` in the state gets `"by"` and `"again":bool`; new `sends[]`: `{"message","done","total","speed","state","by"}`.
4. `Media.tsx`: `IconButton` `pause` or `play`; a `Menu` item `Cancel download`. Keys: `desk.pause` = "Pause", `desk.goOn` = "Continue", `desk.pausedAt` = "Paused at {done}", `desk.pausedByThem` = "{name} paused this", `desk.startedAgain` = "Started again", `desk.cancelDownload` = "Cancel download".
5. Tests: a host stopped and started from the same folder goes on; pause from each side; a `temp_path` outside the folder and a symbolic link are refused.

**Do not touch** — `gd_chat.c` beyond replacing a line; `tr_transfer_begin_upload`.

**Verification** — `LINUX_TEST`; `DESKTOP_TEST`.

**Line cap** — `gd_chat_fetch.c` (430) ≤ 490, `gd_chat_fetch_store.c` ~150; `tr_transfer.c` has an exception today: do not raise it, put the two functions into `tr_transfer_keep.c`. **Context Sync** — `linux/CONTEXT.md`.

---

## Slice 10 — Android: `Send files` that goes on

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/nearby/NearbyWire.kt` | edit | `NearbyOffer.tid`, `NearbyReply.file`, `NearbyReply.at` |
| `A/nearby/NearbyParts.kt` | create | the receiver's parts: `parts.json` |
| `A/nearby/NearbyOutbox.kt` | create | the sender's transfers: `outbox.json`, retries, pause |
| `A/nearby/{NearbyReceive,NearbyTransfer,NearbyHub}.kt` | edit | R27 |
| `AT/{NearbyPartsTest,NearbyInteropTest}.kt` | create, edit | tests |

**Edit instructions**

1. The wire as R27. `tid` is 16 hex digits, else the offer is `invalid`. `file` and `at` are read only from an `accept` to an offer with `tid`, and must lie within the offer, else `invalid`.
2. Receiver: with `tid`, `save()` starts at the kept place, uses `Saver.keep()` in place of `discard()` when the end was `connection`, `size` by a cut, or `paused`, and writes `{"tid","peer","files":[{"name","size"}],"file","at","location","saved","at_ms","by"}`. Without `tid` nothing changes.
3. A known `tid` from the same peer with the same list goes on without `onRequest`; `onDirect` is called so that the screens show it. Other files: `invalid`. The peer is the key that TLS proved.
4. Sender: `NearbyOutbox` keeps the sources as content links with a persisted read permission; when Android gives none, the transfer works but its history entry says `Choose the file again` after a restart. It puts `tid` in only when `can` says 3.6 or later (R26), and at most one transfer to each device runs.
5. Retries as R27, driven by a timer and by the device list; a file with another size or `mtime` ends with `changed`.
6. Speed: over steps of 500 ms, `0.5 old + 0.5 new`, as `ChatFetch`; `NearbyTransfer` gets `speed`, `tid`, `by`.
7. Tests: a cut in the middle of file 2 of 3 goes on there, byte for byte the same; a stranger is asked once; another list under the same `tid` is refused; an old receiver (no `file`) starts at 0; an old sender (no `tid`) leaves no part; 7 days.

**Do not touch** — the question for a stranger, the guard, transfers over Bluetooth (at most 1 MiB, no `tid`).

**Verification** — `ANDROID_TEST`; `NearbyInteropTest` still passes against the C code.

**Line cap** — `NearbyParts.kt` ~150, `NearbyOutbox.kt` ~260, `NearbyTransfer.kt` ≤ 400. `NearbyHub.kt` is full: sending moves out of it into `NearbyOutbox`. **Context Sync** — `android/CONTEXT.md`.

---

## Slice 11 — Linux: `Send files` that goes on

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/nearby/tr_nearby_wire.{c,h}` | edit | `tid`, `file`, `at` |
| `linux/src/nearby/tr_nearby_parts.{c,h}` | create | the receiver's parts |
| `linux/src/nearby/tr_nearby_outbox.{c,h}` | create | the sender's list, retries, pause |
| `linux/src/nearby/{tr_nearby_send,tr_nearby_receive,tr_nearby_receive_files}.c`, `tr_nearby.h` | edit | R27; `speed` in `tr_nearby_transfer_t` |
| `linux/src/host/tr_host_nearby.c` | edit | actions `pause`, `resume`; state |
| `linux/tests/test_nearby_parts.c` | create | the cases of Slice 10 item 7 |

**Edit instructions**

1. As Slice 10 items 1 to 6, with `~/.config/ghostdesk/nearby-parts.json` and `nearby-outbox.json` (0600). Sources are absolute paths with device, inode, size and `mtime`; one that differs ends with `changed`.
2. `keep` and `reopen` are those of Slice 9.
3. `ghostdesk nearby` shows speed and `Paused`; `ghostdesk nearby pause|resume <id>`.

**Do not touch** — who is trusted, `tr_nearby_space_problem`.

**Verification** — `LINUX_TEST`; `python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli` and `--android` in the container → `"ok": true` (77 is not a pass).

**Line cap** — `tr_nearby_send.c` (449) ≤ 480; `tr_nearby_wire.c` (400) ≤ 450. **Context Sync** — `linux/CONTEXT.md`.

---

## Slice 12 — Android: page `Transfers`

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/transfers/TransferLog.kt` | create | `TransferEntry`, `TransferLog` (`transfers.json`, 200) |
| `A/ui/transfers/{TransfersPage,TransferRow}.kt` | create | the page |
| `A/{AppRoutes,AppNav}.kt`, `A/ui/hub/{HubScreen,HubParts}.kt` | edit | `FeatureRoutes.TRANSFERS`; button and `TransferProgressCard` lead there; speed |
| `A/folders/FolderVisit.kt`, `A/ui/folders/FolderScreen.kt` | edit | `FolderTransfer.speed`; entries |
| `AT/TransferLogTest.kt`, `Screens.kt` | create, edit | tests, pictures |

**Edit instructions**

1. `TransferLog` joins three sources into one list: `ChatFetches.states` and `ChatBlobs` jobs, `NearbyOutbox` and incoming transfers, `FolderVisit.transfer`; an entry as R27. Running ones are not written more often than every 5 s.
2. Order: running, waiting, paused, then the rest by `end`, newest first.
3. Actions: running → `Pause` (folder: `Cancel`); paused by me → `Continue`; waiting → `Pause`; failed, cancelled → `Try again` when the source is known; done, incoming → `Open` (`ACTION_VIEW` of `where` with read permission; no app: `No app can open this file.`). The three dots: `Cancel`, `Remove from list`. The page menu: `Clear finished`.
4. A notification of a running transfer has `Pause` and opens this page.
5. Texts: `Sending to {name}`, `From {name}`, `{done} of {size} · {speed}/s · {time} left`, `Waiting for {name}`, `Paused`, `{name} paused this`, `Done · {time}`, `Cancelled`, `The file changed. Send it again.`, `Not enough free space.`. `time left` only after 3 s of speed.

**UI** — Sibling: `ui/logs/LogsScreen.kt` · Recipe: List · Components: `PageBar` with menu, `PageRow` with `IconTile` (`Icons.Outlined.UploadFile`, `Icons.Outlined.Download`), `RowLine`, `LinearProgressIndicator` as in `TransferProgressCard`, `GhostState` (`CALM`, `No transfers yet`, `Files you send and receive stand here.`). Entry in the Devices bar: `IconButton` `Icons.Outlined.SwapVert`, `Transfers`, with a `Badge` of the number running. The bar then has two icon actions; what else is there goes into its menu.

**Do not touch** — `FileTransferService` for saved computers beyond reporting its state.

**Verification** — `ANDROID_TEST`; `UI_CHECK` with `transfers`, `transfers-empty`, 60-character names, 200 % type.

**Line cap** — `TransferLog.kt` ~220, page ~200, row ~150. **Context Sync** — `android/CONTEXT.md`, `icm/docs/ui-kit.md`.

---

## Slice 13 — Desktop: page `Transfers`

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_transfer_log.{c,h}` | create | R27 history, state `transfers`, actions |
| `desktop/src/ui/transfers/{Transfers.tsx,transfersModel.ts,transfers.css}` | create | the page |
| `desktop/src/ui/{nav.ts,shell/Shell.tsx,shell/Rail.tsx,devices/{DeviceList,Activity}.tsx}` | edit | place `transfers` within `devices`; `IconButton` in the list's `actions`; speed |
| `desktop/src/{shared/state.ts,main/calls.ts}`, words, `desktop/test/transfers.test.tsx`, `linux/tests/test_transfer_log.c` | edit, create | |

**Edit instructions**

1. The host joins chat, nearby and folder transfers as Slice 12 item 1 into `services.transfers.list`; actions `pause`, `resume`, `cancel`, `again`, `remove`, `clear` with an `id`. File `transfers.json` (0600).
2. The page as Slice 12 items 2, 3 and 5. `Open` is a new call `transferShow(id)` in `desktop/src/main/main.ts` beside `revealDownloads`: `shell.showItemInFolder` with the path of the host's entry of that id, never a path from the page.
3. Keys: `desk.transfers` = "Transfers", `desk.transfersNone` = "No transfers yet", `desk.transfersNoneText` = "Files you send and receive stand here.", `desk.sendingTo` = "Sending to {name}", `desk.fromName` = "From {name}", `desk.timeLeft` = "{time} left", `desk.tryAgain` if absent, `desk.removeFromList` = "Remove from list", `desk.clearFinished` = "Clear finished", `desk.fileChanged` = "The file changed. Send it again."

**UI** — Sibling: `devices/Activity.tsx` · Recipe: List · Components: `ListPane` entry, `PageTitle` with `Menu`, `Row`, `.progress`, `IconButton`, `Empty`.

**Do not touch** — the rail's four parts.

**Verification** — `LINUX_TEST`; `DESKTOP_TEST`; `UI_CHECK`.

**Line cap** — `gd_transfer_log.c` ~300, `Transfers.tsx` ~180. **Context Sync** — `desktop/CONTEXT.md`, `linux/CONTEXT.md`.

---

## Slice 14 — Block `fetch-e2e`: pause, restart, send

**Files** — `.blocks/fetch-e2e.py` (edit: `STORIES`, one function for each new story), `.blocks/INDEX.md` (one line).

**Edit instructions**

1. `restart`: 8 Mbit/s, 20 MiB; at 30 % the reader's host is stopped and started from the same folder; it must begin at or above the bytes kept and end with the same SHA-256 within 60 s.
2. `pause`: at 30 % the reader pauses, for 5 s no byte may come, `resume` goes on; then the same from the holder's side.
3. `send`: `Send files` of 3 files with 20 MiB in all between own devices, the link cut for 10 s in the second file; no file starts again, all hashes agree.
4. `old`: reader of this build, holder of the 3.5.0 package if `--old-bin` is given; without it the story is `skipped` and says so.

**Verification** — in the offline container: `python3 .blocks/fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli --stories restart,pause,send` → `"ok": true`; then all stories.

**Do not touch** — the limits of the present stories. **Line cap** — ≤ 330. **Context Sync** — `.blocks/INDEX.md`.

---

## Slice 15 — Android: who shares with me

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/folders/FolderLook.kt` | create | `FolderLook`, `SharedBy`, `shared-with-me.json` |
| `A/ui/folders/FoldersTab.kt` | edit | `Segments` `My files`, `Shared with me`; `DeviceFolders` |
| `A/nearby/NearbyHub.kt` | edit | `folderLook` |
| `AT/FolderTest.kt`, `Screens.kt` | edit | |

**Edit instructions**

1. `FolderLook` opens the service `folder` to each own device and friend in reach, reads `shares` from `accept`, and closes with `ended`: no change of the contract, so older devices work. When the tab opens, when the device list changes while it is open, and every 60 s while it is open; at most 4 at once; never over Bluetooth alone.
2. `data class SharedBy(val id: String, val name: String, val type: String, val folders: List<String>, val online: Boolean)`. Kept by id with the folder names. An empty answer removes the entry; a device away keeps its last one; `unpaired`, `hidden` or the end of a friendship removes it.
3. The list shows only such entries: title the device name, for a friend `{device} · {person}`, line `{folder}, {folder}` cut to one line, or `Offline`. A tap opens `FolderScreen`; with exactly one folder it opens that folder.
4. Until the first answers came: the kept entries; none kept: `GhostState(SEARCHING, "Looking for shared folders", …)` after 300 ms. Then empty: `Nobody shares a folder with you yet`, `When one of your devices or a friend shares a folder, it stands here.`

**UI** — Sibling: `ui/folders/FoldersTab.kt` · Recipe: List · Components: `PageBar`, `Segments`, `PageRow`, `RowLine`, `GhostState`.

**Do not touch** — `FolderHost` and the levels; `FolderVisit`.

**Verification** — `ANDROID_TEST` with: nothing shared is not listed; one that stops goes; away stays dimmed; Bluetooth alone is not asked. `UI_CHECK`.

**Line cap** — `FolderLook.kt` ~170. **Context Sync** — `android/CONTEXT.md`.

---

## Slice 16 — Android: `My files`

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/AndroidManifest.xml` | edit | `MANAGE_EXTERNAL_STORAGE`; `READ_EXTERNAL_STORAGE` and `WRITE_EXTERNAL_STORAGE` with `maxSdkVersion="29"`; `requestLegacyExternalStorage` |
| `A/folders/LocalFiles.kt` | create | `LocalFiles`, `LocalEntry`, `localPathOk` |
| `A/folders/FileTree.kt` | create | `ShareTree` over a folder's path |
| `A/folders/FolderHost.kt`, `A/nearby/NearbyHub.kt` | edit | `trees` picks `FileTree` for `/…`, `DocumentsTree` for `content:` |
| `A/ui/folders/MyFiles.kt` | create | the page part |
| `A/ui/folders/{SharesScreen,FoldersTab}.kt`, `A/ui/share/ShareTargetDialog.kt` | edit | shared mark; send from here |
| `AT/{LocalFilesTest,FolderTest}.kt` | create, edit | |

**Edit instructions**

1. `localPathOk(path)`: the canonical path is inside one of `Environment.getExternalStorageDirectory()` or a removable volume of `StorageManager`, and not inside `Android/data`, `Android/obb` or a folder of this app. Checked at every list, open, share and send, so a symbolic link cannot lead out.
2. `LocalFiles.list(path)`: folders first, then by name with `Collator`; names that begin with a dot are left out unless `Show hidden files` in the menu is on. Read on `folderIo`, 500 rows at a time.
3. The start shows the volumes (`This phone`, `SD card`) and shortcuts `Downloads`, `Pictures`, `Documents`, `Videos`, `Music` where they exist, then `Shared by me` with the present shares.
4. A tap on a folder goes in, on a file opens it (`ACTION_VIEW` through the `FileProvider`); a long press selects. With a selection the bar has `Send`, which opens `ShareTargetDialog` with sources made from the files (own devices, friends, chats; at most 64). For one selected folder: `Share folder`, which makes the share with the path and opens `ShareSheet`.
5. Permission: from Android 11 `Environment.isExternalStorageManager()`, asked with `ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION`; before it the two storage permissions. Looked at again on every resume.
6. `FileTree` follows the rules of `ShareTree`: names, hidden `.ghostdesk-*.part`, no symbolic links, `why` words. A share by path whose permission is gone is `available = false`.
7. Tests: paths out of the volume, links, `Android/data`; the `ShareTree` cases of `FolderTest` also run on `FileTree`; no permission.

**UI** — Sibling: `ui/folders/FolderScreen.kt` · Recipe: List · Components: `PageBar` (selection: number and `Send`), breadcrumbs as in `FolderScreen`, `PageRow` for shortcuts, `EntryRow` for entries, `GhostState`. Strings: without permission `Your files, in one place` / `Lightsout can show your folders so that you can send files and share folders from here. Nothing is shared until you choose it.`, `Show my files`, `Choose a folder`; mark `Shared with {n} devices`; `This folder is empty.`

**Do not touch** — shares that exist (`content:`) and their permissions; no rename, no delete here.

**Verification** — `ANDROID_TEST`; `UI_CHECK` with `my-files-start`, `my-files-folder`, `my-files-selected`, `my-files-no-permission`.

**Line cap** — `MyFiles.kt` ~280, `LocalFiles.kt` ~150, `FileTree.kt` ~140. **Context Sync** — `android/CONTEXT.md`; `icm/_rules/05-security-and-secrets.md`: one line, "All files access: `localPathOk` at every use".

---

## Slice 17 — Linux and desktop: the same words and rule

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_share_look.c`, `gd_share_internal.h`, `gd_share_page.c` | create, edit | `gd_share_look_tick`; state `from`; action `look` |
| `desktop/src/ui/folders/{FolderList,Shares}.tsx`, `desktop/src/shared/state.ts`, `desktop/src/main/calls.ts` | edit | list from `services.folder.from` |
| words, `desktop/test/folders.test.tsx`, `linux/tests/test_share_look.c` | edit, create | |

**Edit instructions**

1. `gd_share_look`: as Slice 15 items 1 and 2; `"from":[{"id","folders":[string],"online":bool}]`; it asks only while the page called `look` within 90 s. It uses channels of its own and leaves `visit` alone.
2. `FolderList`: first row `My shared folders`; section `Shared with me` with only the devices of `from`, `text` = the folder names, away ones `dim`. Empty: `Empty` with the texts of Slice 15.
3. Keys changed: `hub.folders.mine` = "My shared folders", `desk.fromDevices` = "Shared with me"; new `desk.nobodyShares`, `desk.nobodySharesText`.
4. `Shares`: `desk.sharesText` = "Folders of this computer that others may open. Choose who sees each one."

**UI** — Sibling: `folders/FolderList.tsx` · Recipe: List · Components: `ListPane`, `Row`, `Empty`.

**Do not touch** — `Browse.tsx`, the levels.

**Verification** — `LINUX_TEST`; `DESKTOP_TEST`; `UI_CHECK`.

**Line cap** — `gd_share_look.c` ~200. **Context Sync** — `linux/CONTEXT.md`, `desktop/CONTEXT.md`.

---

## Slice 18 — Numbers in both viewers, first measurement

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/call/CallPeer.kt` | edit | `stats(done)`, `LiveNumbers` |
| `A/live/LiveHub.kt`, `A/ui/live/LiveScreen.kt` | edit | `LiveView.fps`, `ms`, `slow` reach `LiveScreenView` |
| `desktop/src/ui/{live/{useLive.ts,LivePage.tsx},call/peer.ts}` | edit | `slow` while under 5 pictures a second for 3 s on an open session |
| `icm/specs/03-implement/output/changes.md` | edit | the table of the measurement |

**Edit instructions**

1. Viewer, once a second: from `inbound-rtp` of video `framesPerSecond`, `framesDropped`, `jitterBufferDelay / jitterBufferEmittedCount`, `frameWidth`, `frameHeight`; from the selected pair `currentRoundTripTime`. Sender, to the app's log once at the end of a session and without names: `encoderImplementation`, `qualityLimitationReason` and its durations, `framesPerSecond`, `targetBitrate`, `frameWidth`.
2. `slow` true: the line `Slow pictures until {name} allows video` (Android has it; desktop `desk.liveSlow`).
3. **Measure with the owner**, Pixel 5 to this computer on the LAN, video accepted, 30 s of scrolling in Settings, three runs each: view only, control as an own device, control as a friend. Write for each: pictures a second (median, least 2 s), delay, dropped, size, limitation reason. Tap to picture: film both screens at 240 pictures a second with another phone, 10 taps, median.
4. The same three without scrolling by hand but with `adb shell input swipe`, so that a later run can be compared.

**Do not touch** — sizes and bitrates: this slice only measures.

**Verification** — `ANDROID_TEST`; `DESKTOP_TEST`; the table is filled. Without the owner at hand the slice stops here and says so.

**Line cap** — `CallPeer.kt` (257) ≤ 310. **Context Sync** — none.

---

## Slice 19 — Sharper picture, lighter control, second measurement

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/call/CallCapture.kt` | edit | `captureSize(width, height, longest)` |
| `A/call/CallPeer.kt` | edit | `liveVideoTune`, `VideoTune.longest`; H.264 high profile |
| `A/live/LiveHub.kt` | edit | the size by route |
| `A/remote/{RemoteTarget,RemoteAccessibilityService}.kt` | edit | `guarded()` once for a press |
| `desktop/src/ui/call/peer.ts` | edit | `preferred`: high profile before baseline for the screen line |
| `AT/{CallTest,RemoteTargetTest,LiveTest}.kt`, `desktop/test/live.test.tsx` | edit | |

**Edit instructions**

1. LAN: longest side 1920, at most 12 Mbit/s, start 5; the Internet and through a node: 1280 and 3 Mbit/s as now. A call that shares its screen stays at 1280.
2. `DefaultVideoEncoderFactory(egl, true, true)`; in `preferredCodecs` and `preferred`, for the screen line only, `640c` ranks before `42e0`. The other line is unchanged. An older app offers only `42e0`, and then that is used.
3. `RemoteSession.point`: for a friend `guarded()` is asked at phase 1 and then again when 250 ms passed, on the thread of the channel, never for phase 0 in between; a press that becomes guarded is lifted with `cancel()`. `consenting()` stays at every packet.
4. By the table of Slice 18, and only for the line that applies:

| Measured | Change |
|---|---|
| `qualityLimitationReason` `cpu` for over 10 % of the time, or under 50 pictures a second at 1920 | longest side 1600, then 1280, the largest that holds 50 |
| `bandwidth` for over 10 % on the LAN | start 8 Mbit/s |
| `encoderImplementation` is software | stop and report: the cause is the choice of encoder |
| delay over 60 ms with a round trip under 10 | desktop: `jitterBufferTarget` 0 on every `ontrack`, not only the first |
| tap to picture over 120 ms with pictures in order | `STEP_MS` 16 → 8 |

5. Measure again as Slice 18 item 3, and write both tables side by side.

**Do not touch** — what a friend may do (`remoteMayDo`), the owner's question, calls.

**Verification** — `ANDROID_TEST` with: a friend's press over Lightsout's own window is refused at the press and lifted within 250 ms when it moves there; `DESKTOP_TEST`; requirement 20 holds in the second table. If it does not, the slice is not `pass`: report the numbers.

**Line cap** — all under 500. **Context Sync** — `icm/_rules/11-stack-adapters.md`: the sizes and rates.

---

## Slice 20 — Features, site, history, all checks

**Files** — `icm/docs/{features.md,features/{devices,people,host}.md,ui-kit.md,history.md,site-coverage.json}`, `README.md`, `site/{index,features}.html` (`#next` and the feature texts), every `CONTEXT.md` a slice named.

**Edit instructions**

1. Each new feature with purpose, limits, what was tested and what was not (`icm/_rules/12-feature-catalog.md`): Connection details, dimmed actions, transfers, My files, Shared with me, live screen numbers.
2. `features/devices.md`: the page `Connection` and the reasons for dimmed actions, beside what 3.5.0 wrote about servers and relays.
3. Run every suite: `LINUX_TEST`, `ANDROID_TEST` with `:app:minifyReleaseWithR8`, `DESKTOP_TEST`, `node … tests/*.test.mjs`, and in containers `net-e2e`, `reach-e2e`, `nearby-e2e`, `fetch-e2e`, one after the other for `reach-e2e` (its story `two-routers` timed out once beside two other suites).

**Verification** — all pass; `python3 -I icm/_tools/links.py` → `0 broken`; `check_caps.py` → `0 violations`; `check_icm.py` → `0 violations`; `UI_CHECK`.

**Do not touch** — `#latest`. **Line cap** — site pages ≤ 500. **Context Sync** — this slice.

---

## Final gated step (irreversible — fresh explicit approval required)

- [ ] By hand with this computer, the Pixel 5 and, if they agree, a friend's phone: the page `Connection` on Wi-Fi, over the Internet, through the relay by UDP and by port 443, and away; dimmed `Control` with Accessibility off; a 500 MB file paused, the app closed, the phone restarted, continued; `My files` with the permission given and taken away; the phone's screen.
- [ ] Push to `main` and release 3.6.0 (moves `#next` into "What's new"), watch CI, update this computer and the Pixel.

## Risks

- **All files access** is a strong permission. It is asked for only on `My files`; every path is checked at every use (Slice 16 item 1).
- **Half a file on disk** could be used to write elsewhere: `reopen` accepts only our own part files in the downloads folder (Slice 9 item 1).
- **`tid`** lets a stranger go on without a question for 7 days, but only the same files from the same proven key.
- **`guarded()` less often**: up to 250 ms in which a friend's finger that already pressed elsewhere could reach Lightsout's own window. It is lifted then; a new press is always checked first.
- **Android removes unfinished downloads** (`IS_PENDING`) after about a week by itself; the 7 days of R27 are not longer than that.
- **High profile** may not be decoded in hardware by an old phone; the offer keeps baseline as the second choice.
- Slices 18 and 19 need the owner's tap on Android's question.
