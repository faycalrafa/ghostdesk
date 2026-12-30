# Master plan — A relay that carries everything

- Run slug: `relay-for-everything` (the archive folder becomes `icm/_archive/runs/YYYY-MM-DD-relay-for-everything/`)
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: approved 2026-12-29

## Goal

Version 3.5.0 with `lightsout-relay` 0.3.0: a server that lets in whom its owner wants, with limits and without traces in its log; phones as full clients; and a device link that goes directly when it can, over the relay when it must, and over port 443 where UDP is blocked.

## Order of versions

3.4.0 is released first. This run is 3.5.0. The features plan is 3.6.0 (`icm/docs/plans/3.6.0-details-transfers-folders/`). Before Slice 1: `git tag --list v3.4.0` must print the tag, else stop and say so.

## Inputs read

- `relay/src/{turn,turn_handlers,turn_auth,ports,session,signal,signal_msg,identity,checks,config,registry,stun_wire,metrics,logbuf,admin,main,lib}.rs`, `relay/{Dockerfile,README.md,Cargo.toml,masters.json}`
- `shared/reach/{lo_reach.h,lo_stream,lo_meet,lo_stun,lo_dht,lo_dht_nodes,lo_record}.c`
- `linux/src/net/{gd_net,gd_net_link,gd_net_people,gd_net_send,gd_net_page,gd_net_ws,gd_dir,gd_dir_turn,gd_dir_page,gd_masters}.{c,h}`, `linux/src/services/{gd_call_page,gd_call_bridge}.c`
- `android/.../reach/{NetHub,NetHost,NetPeople,NetSocket,NetWire,RelayClient,ReachNative}.kt`, `call/{CallPeer,CallHub}.kt`, `live/LiveHub.kt`, `android/app/src/main/cpp/*.c`
- `.blocks/{net-e2e,relay-e2e,reach_net,net-fakes,tls-front,masters-header}.py`, `icm/docs/{reach,nearby-services,ui-kit}.md`, `icm/_rules/{01,02,05,07,08,11,15}-*.md`

## How to read this plan

- Each executor reads `AGENTS.md`, its slice and the files the slice lists. Slice 1 writes R22 to R25; afterwards they are read-only.
- `A/` = `android/app/src/main/java/com/ghostdesk/android/`; `AT/` = `android/app/src/test/java/com/ghostdesk/android/`.
- Cap 500 lines. Near it: `gd_dir.c` (476), `turn_handlers.rs` (457), `gd_net.c` (415), `gd_net_ws.c` (414), `relay-e2e.py` (491). No new `cap-exception`.
- `RELAY_TEST` = `docker build --target test -f relay/Dockerfile relay` → exit 0 (clippy without warnings, all tests). `RELAY_BIN` = `bash scripts/build-relay-bin.sh --out dist/relay`.
- `LINUX_TEST` = `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'` → `100% tests passed`.
- `HOOKS_BUILD` = the same into `linux/build-hooks` with `-DGHOSTDESK_ENABLE_HUB_UI=OFF -DGHOSTDESK_TEST_HOOKS=ON`.
- `ANDROID_TEST` = `(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug)` → `BUILD SUCCESSFUL`.
- `DESKTOP_TEST` = `(cd desktop && bun install --frozen-lockfile && bun run types && bun test && bun run build)` → `0 fail`.
- `UI_CHECK` as in `icm/_rules/15-ui-consistency.md` §7. Desktop strings: English here, eight languages with `.blocks/i18n-add.py`.
- The e2e blocks run in CI, or here in an offline container that may make namespaces; exit 77 is **not** a pass. Offline container command: `docker run --rm --network=none --privileged -v /usr:/usr:ro -v /lib:/lib:ro -v /lib64:/lib64:ro -v /etc/ssl:/etc/ssl:ro -v "$(pwd)":/work:ro -w /work --env PATH=/usr/sbin:/usr/bin:/sbin:/bin alpine:3.22 /usr/bin/python3 .blocks/<script>.py <args>` (for `--android` runs needing JDK/Gradle/writable workspace, mount `/home/faycal/Android:/home/faycal/Android:ro`, `/home/faycal/.gradle:/root/.gradle`, and `"$(pwd)":/work` rw).
- A new `.c` file goes into `TR_LINUX_SOURCES`, into `android/app/src/main/cpp/CMakeLists.txt` when it is in `shared/`, and into the test targets its slice names.
- **Nothing of this run is put on a public server before the final gated step.** Tests use local addresses only.
- Never log an address, device id, name, code or credential, on any side.
- Every slice ends with `python3 -I icm/_tools/check_caps.py` → `0 violations`. Rollback, unless said otherwise: `git checkout -- <changed files>`, `git clean -f <new files>`.

## Slice checklist

**Part A — ground**
- [x] Slice 1 — Versions, contracts R22 to R25

**Part B — a safe server**
- [x] Slice 2 — Peers, credentials, open doors, log
- [x] Slice 3 — Who is let in
- [x] Slice 4 — Limits for each device
- [x] Slice 5 — Knocks through the server
- [x] Slice 6 — TURN inside a WebSocket
- [x] Slice 7 — Home relays under the same rules

**Part C — the shared link**
- [x] Slice 8 — TURN client in `shared/reach`
- [x] Slice 9 — Several ways for one stream

**Part D — computers**
- [x] Slice 10 — Linux: link over the relay
- [x] Slice 11 — Linux: servers, knocks, own server

**Part E — phones**
- [x] Slice 12 — Android: client of a master
- [x] Slice 13 — Android: mailbox
- [x] Slice 14 — Android: link over the relay
- [x] Slice 15 — Relay for calls and live screens

**Part F — screens**
- [x] Slice 16 — Android: page `Servers`
- [x] Slice 17 — Desktop: page `Servers`

**Part G — proof**
- [x] Slice 18 — End to end: strict, blocked, lost, direct
- [x] Slice 19 — End to end: stranger, limits, private, old
- [x] Slice 20 — Deployment guide and image
- [x] Slice 21 — Features, site, history, all checks

---

## Slice 1 — Versions, contracts R22 to R25

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts` | edit | `3.4.0` → `3.5.0`; `versionCode` 29 → 30 |
| `relay/Cargo.toml`, `relay/Dockerfile` | edit | `0.2.0` → `0.3.0` |
| `icm/docs/reach.md` | edit | `## R22` to `## R25` at the end; one line in R6, R16, R17, R19 |
| `relay/README.md` | edit | the warning of item 4 on top |
| `linux/tests/test_sync.c` | edit | `test_away`, line 226 |
| `site/index.html` | edit | `<section id="next" data-after="3.4.0">` |

**Edit instructions**

1. Change the version places, nothing else in them.
2. Append to `reach.md`, word for word:

```markdown
## R22 — Who a server lets in, and how much

- `ACCESS` = `owner` (when absent), `invite`, `public`. After `prove` a device that is not let in gets `{"type":"error","error":"not allowed"}` and the connection ends. In `owner` and `invite` mode `welcome` has `"role":"owner"|"own"|"friend"|"guest"`, in `public` mode `"role":"public"`; always `"features":["post","wss","limits"]`.
- **Owner**: `{"type":"enter","code":string ≤ 64}` right after `prove` in place of waiting for `welcome`: with the `SETUP_CODE`, while there is no owner, this device becomes the owner; with an invitation it becomes a guest. Wrong: `not allowed`. Five wrong codes from one address in 10 min: the address waits 10 min.
- Role `owner` and `own` may send: `{"type":"people_set","own":[ids],"friends":[ids]}` (whole lists, 64 and 512; the owner stays), `{"type":"invite","uses":1–50,"days":1–90}` → `{"type":"invite","code","till"}`, `{"type":"uninvite","code"}`, `{"type":"remove","device"}`, `{"type":"people"}` → `{"type":"people","own":[P],"friends":[P],"guests":[P],"invites":[{"code","left","till"}],"month":"YYYY-MM","bytes","limit"}`, `P` = `{"device","bytes","seen":day}`. Others get `not allowed`.
- Whoever is taken off loses connections and allocations within 5 s.
- **Mark** of a device: the first 16 digits of its id; it stands in the TURN username (`<expiry>:<mark>`) and counts all its connections and allocations together.
- **Limits**: speed in each direction by a bucket that holds one second and at least 256 KiB, what is over is dropped; bytes of the month (UTC), allocations, connections. Refused: TURN `486`; message `{"type":"limit","what":"month"|"allocations"|"connections"|"server","till":Unix s?}`. At the end of the month's bytes the allocations end.
- Files in `CACHE_DIR`, 0600: `access.json`, `usage.json` (`{"v":1,"month","marks":{mark: bytes},"before":{…}}`, written every 60 s and at the end).

## R23 — Knocks through a server

- A server passes what a Nostr relay passes for R6, and stores nothing. `{"type":"listen","keys":[x-only key of 64 hex, at most 2]}`; `{"type":"post","to":key,"data":base64 of ≤ 4096 bytes}` → `{"type":"posted","data"}` to every connection that listens to `to`, and `{"type":"post_ok","heard":int}` to the sender. 60 posts a minute for each device. `data` is the sealed record that also goes to kind 20445.
- A device is connected to at most 3 servers: the source of the directory (R16), and up to 2 others that let it in. It listens and posts on all. The order of R16 begins with the servers added by the owner of the device, then those a friend named, then the list.
- **Server link**: `lightsout://server?v=1&u=<wss address, percent-encoded>&c=<code>`. **Named by a friend**: `friend` `{"op":"card"}` and its answer get `"servers":[{"id","signal_url","api_url","region"}]`, at most 2, own servers whose friends switch is on. Kept in `servers.json` with `by` = the person.
- A knock goes at once to all servers, to Nostr and to the DHT. It waits for the DHT lookup only when no server is connected.

## R24 — The link over a relay (extends R6)

- One **allocation** (RFC 8656, UDP) for each device and relay, for all links. Made when a device is wanted that has no route, and when a knock comes; ended 60 s after the last link that needs it. The knock waits up to 1 s for it. Its relayed address is the **last** entry of `ep` in the knock and in `here`.
- **Permission** for every public address in the `ep` of the other side. During the first 3 s of a meeting nothing is sent through the relay and what comes from it waits; then it takes part.
- An old device needs to know nothing: the relayed address is one more address for its `LO1`.
- **Ways** of a stream between devices of 3.5: a knock and `here` with `"w":1`. Packets `LO2` ‖ the 8 bytes of `n` ‖ kind ‖ 32-bit number: 1 `ask`, 2 `back` (the same number), 3 `use`, 4 `at` (then up to 6 addresses of 6 bytes, the relayed one last). Each side sends on one way and takes packets from every way that answered an `ask`. At most 4 ways.
- **To a direct way**: from the relay, after 10 s, 30 s, then every 2 min, and 1 s after the network changed: `at`, then `ask` to each address every 200 ms for 3 s; three `back` in a row → `use`, and it sends there.
- **To a relay**: no packet for 4 s while data waits, or `ask` unanswered three times → the best other way that answers; none → a new allocation at the next relay, told by a record `{"t":"ways", …as knock, "l":the 16 hex digits of the link's n}` through servers and Nostr. `sig` over `lightsout-ways-v1\n` + n + `\n` + l + `\n` + target id + `\n` + at + `\n` + ep joined. It counts for a living link with that device only.
- The stream itself, its numbers and its TLS stay. 30 s of silence on all ways end it.
- What runs through a relay is sealed by the TLS of R6; the relay can drop it, not read or change it.

## R25 — TURN over port 443

- `wss://<server>/relay`: each binary message is one STUN message or one ChannelData, without padding, at most 1500 bytes; text ends the connection. The answer to `turn` for the server's own relay gets `"wss":"wss://host[:port]/relay"`. Login, allocation and limits are those of UDP; the client is the connection in place of its address.
- 10 s without a good `Allocate`: closed. At most 256 KiB wait for a client; what comes above that is dropped, as on a line that is full.
- Used when three STUN questions to the relay over UDP stay without an answer, and tried again over UDP after 10 min and at a change of network.
- The TLS is that of the web server in front, on the usual port with the usual certificate. The server speaks plain HTTP to it on 127.0.0.1.
```

3. In R6 add to "No meeting within 12 s": "Since 3.5 the relay of R24 comes before this." In R16 to the handshake: "R22 may refuse." In R17: "Since 0.3 `OPEN_NODES` says only who may be a node, not who is let in." In R19: "Phones since 3.5."
4. In `relay/README.md`, directly under the title:

```markdown
> **Do not put version 0.2.0 or older on a public address.** It passes packets to private addresses beside the server, lets in every device that proves a key, and has no limit for a device. Wait for 0.3.0 and use the guide of that version.
```

5. In `test_sync.c` replace line 226 by `WAIT(media(&g_b, got) == 1);` and three asserts, one for each part of the old condition, so that a failure says which.
6. `site/index.html`: the section with the markup that `git show e9d47af:site/index.html` has at `id="next"`, three items: `data-feature="internet"`: "Everything works over the internet, on phones too, without Tailscale."; `data-feature="relay-server"`: "Your own server, for your devices and friends only."; `data-feature="calls"`: "Works where a network blocks everything but web pages."

**Do not touch** — R1 to R21 beyond item 3; `#latest`; the image on Docker Hub.

**Verification** — `node --experimental-default-type=module --test tests/*.test.mjs` → `# fail 0`; `python3 -I icm/_tools/links.py` → `0 broken`; `test_sync` 10 times → 10 × `test_sync: ok`.

**Line cap** — `site/index.html` ≤ 500. **Context Sync** — contracts only.

---

## Slice 2 — Peers, credentials, open doors, log

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `relay/src/peer_rules.rs` | create | `PeerRules`, `PeerRules::allows(SocketAddr) -> Verdict` |
| `relay/src/turn_handlers.rs` | edit | `is_peer_ip_allowed` removed; owner check; `handle_send_indication`, `handle_channel_data` |
| `relay/src/{turn,turn_auth}.rs` | edit | `Allocation.by_relay_port`, log lines |
| `relay/src/{signal,session,signal_msg,lib,registry}.rs` | edit | `Join`, `Signal`, `Discover`, `discover_handler`, `PeerMap` removed; log lines |
| `relay/src/{config,main,metrics}.rs` | edit | `ALLOW_PRIVATE_PEERS`; hourly counts |
| `relay/tests/{peers,integration,directory,own_node}.rs` | create, edit | |

**Edit instructions**

1. `Verdict` = `No`, `Out` (send to the network), `Inside(port)` (the server's own public address and the port of a living allocation). The ranges are those of requirement 18 of the spec, as a table of prefixes; IPv6 that carries IPv4 is judged by it. Ports under 1024: `No`. `NODE_PUBLIC_IP` with any other port: `No`.
2. Asked at `CreatePermission` (with port 1024, for the address alone), at `ChannelBind`, **and at each packet** in `handle_send_indication` and `handle_channel_data`, because a permission holds for every port.
3. `Inside(port)`: found through a map from relayed port to allocation; the receiver must have a permission for the server's address; the bytes go to its client directly, with `XOR-PEER-ADDRESS` = the sender's relayed address.
4. `ALLOW_PRIVATE_PEERS=1` makes private ranges and low ports `Out`. In `main.rs`: with it and a public `NODE_PUBLIC_IP` print `ALLOW_PRIVATE_PEERS is for isolated tests only` and exit 2. `allow_loopback_peers` goes; tests set the new field.
5. `Refresh`, `CreatePermission`, `ChannelBind`: the key of the credential must equal `Allocation.key`, else error `441 Wrong Credentials`. A renewed credential has another key: accept it when its username has the same mark and store the new key.
6. Remove `join`, `signal`, `discover`, the HTTP route and `PeerMap`. Unknown types keep `invalid json message`.
7. Log: no `client_addr`, `relayed_addr`, node or device id in any line. `allocation created`, `auth failed`, `node registered` become counters. `main.rs` writes one line an hour: `{"allocations","refused","auth_failures","connections","bytes"}`. A read error is logged by its kind.
8. Tests: each range refused and one public address allowed, for v4, v6 and v4 in v6; port 53 refused; a permission for an address does not open port 22 of the server; two allocations of one server talk inside; another credential gets 441; a grep over the captured log for an address or 32 hex digits finds nothing; `ALLOW_PRIVATE_PEERS` with a public address ends with 2.

**Do not touch** — the wire format of STUN; `ALLOW_PRIVATE_NODES` (endpoints of nodes, not peers).

**Verification** — `RELAY_TEST`; then the probe of the spec's V1, kept as `relay/tests/peers.rs::private_peers_are_refused`.

**Line cap** — `peer_rules.rs` ~160; `turn_handlers.rs` ≤ 480: move `record_alloc_in`, `record_alloc_out` and `parse_turn_user_label` to `relay/src/turn_count.rs` first. **Context Sync** — `relay/CONTEXT.md`.

---

## Slice 3 — Who is let in

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `relay/src/access.rs` | create | `Access`, `AccessMode`, `Role`, `AccessStore` |
| `relay/src/{session,signal,signal_msg,turn,config,lib,main}.rs` | edit | R22; close/`enter` timeout/`Drop` watch; eviction broadcast |
| `relay/tests/access.rs` | create | |
| `relay/tests/{own_node,challenge,directory}.rs` | edit | set `cfg.open_nodes = true` where proved node registration is tested |

**Edit instructions**

1. `Role` = `Owner, Own, Friend, Guest, Public`. `AccessStore::role(device) -> Option<Role>`; in `public` mode a device that is not on a list is `Public`.
2. `on_prove` keeps the device as proved (`self.pending_device = Some(...)`) but **not welcome**: `welcome` follows at once when there is a role; else the session waits 3 s for `enter`, then answers `not allowed` and closes (apps before 3.5 give the whole login 5 s). When `self.closed` is true, drop further messages. When `self.pending_device.is_some()`, ONLY `ClientMsg::Enter` is accepted; every other `ClientMsg` variant sends `{"type":"error","error":"not allowed"}` and closes. Before `prove` in `Owner`/`Invite` mode (when not `token_ok`), every `ClientMsg` except `Hello`, `Prove`, and token-authenticated `Register`/`Heartbeat`/`Unregister` gets `not allowed` (in `Public` mode keep `"not proved"` for unproved `probe`/`directory`/`register` so existing tests in `own_node.rs`/`directory.rs` pass unchanged). `self.proved` is set only with `welcome`, so that every present check of `proved` is right.
3. `enter`: codes are compared with `ct_eq_secret`; the setup code is used up by writing the owner to `access.json` first. Invitations: 12 characters from 32 unmistakable ones, stored in `access.json` as `{ "id": "<first 8 hex of SHA-256>", "hash": "<64-hex SHA-256 of raw 12-char code>", "left": u32, "till": u64 }` — never store the plaintext 12-char code on disk. `invite` returns `{"type":"invite","code":"<raw 12-char code>","till":<unix_s>}` once at creation time; `people` returns `"invites":[{"code":"<8-hex id>","left":<u32>,"till":<u64>}]`; `uninvite` accepts either the raw 12-char code (matched via constant-time SHA-256 against `hash`) or the 8-hex `id`.
4. `people_set`, `invite`, `uninvite`, `remove`, `people` as R22. For `people` before Slice 4, return current UTC `"month": "YYYY-MM"`, per-device `"bytes": 0`, top-level `"bytes": 0`, and `"limit": 0` as placeholders. `Drop`: a watch channel for each device ends its sessions, and `AccessStore::eviction_sender()` broadcasts the device's 16-char mark (`&device[..16.min(device.len())]`) whenever `remove` or `people_set` drops a device.
5. `relay/src/signal.rs`: `handle_ws` checks `session.should_close()` after each `session.handle(...)`, flushes pending `outbox` messages before closing (drop `outbox` and wait up to 500 ms on `writer` instead of immediate `writer.abort()`), arms a 3 s timer when `session.enter_deadline()` is `Some(deadline)` (calling `session.on_enter_timeout()` which sends `not allowed` and closes), and selects on `session.drop_rx_mut()` (a `watch::Receiver<bool>` subscribed from `AccessStore` on `welcome`) to break and close immediately when the device is removed.
6. `relay/src/turn.rs` + `main.rs`: add `pub evictions: Option<tokio::sync::broadcast::Sender<String>>` to `TurnHooks` (default `None` in `TurnHooks::new`/`noop`; wired in `main.rs` from `state.access.eviction_sender()`). In `run_turn_server_with_hooks`, subscribe to `evictions` (when `Some`) and immediately remove every living `Allocation` whose `parse_turn_user_label(&a.user)` matches the evicted mark (abort `a.task`, remove from `by_relay_port`, call `metrics.turn_alloc_closed()`).
7. Config: `ACCESS` (defaults to `AccessMode::Owner` in `Config::from_env()`), `SETUP_CODE` (16 characters or more, else the start fails with the reason). `ACCESS` other than `public` needs a writable `CACHE_DIR`, else exit 2: `ACCESS=<mode> needs CACHE_DIR to remember who is let in`. `OPEN_NODES=1` without `ACCESS`: a warning in the log, `OPEN_NODES=1 no longer lets everybody in. Set ACCESS=public if you want that.` `Config::test_default(mode)` sets `access: AccessMode::Public, setup_code: None` so existing tests stay green unchanged. `Config::relays_itself(&self)` returns `self.mode == Mode::All && self.node_public_ip.is_some() && (self.access != AccessMode::Public || self.open_nodes)`.
8. A damaged `access.json` becomes `access.json.damaged`; nobody is let in until it is repaired or removed. It never falls back to `public`.
9. Nodes: a proved device without `SIGNAL_AUTH_TOKEN` may register only when `state.config.open_nodes` is true (else `not allowed`), or with `SIGNAL_AUTH_TOKEN` as now. In `Owner`/`Invite` mode, an unproved connection without `SIGNAL_AUTH_TOKEN` cannot register (`not allowed`). Set `cfg.open_nodes = true` in `relay/tests/{own_node,challenge,directory}.rs` where proved node registration is tested (keeping `own_node.rs::public_master_gives_credentials_for_its_own_relay`'s initial closed check at `open_nodes = false`).
10. Tests: each mode and role; a stranger gets nothing before and after `not allowed` for **every** message type (a loop over all variants of `ClientMsg`); a used setup code; five wrong codes; restart keeps the lists; `remove` ends an open session and allocation within 5 s.

**Do not touch** — the proof itself (`verify_proof`).

**Verification** — `RELAY_TEST`.

**Line cap** — `access.rs` ~330; `session.rs` (382, less after Slice 2) ≤ 450. **Context Sync** — `relay/CONTEXT.md`; `icm/_rules/05-security-and-secrets.md`: one line, "A server without a readable list lets nobody in."

---

## Slice 4 — Limits for each device

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `relay/src/limits.rs` | create | `Limits`, `Bucket`, `Usage` |
| `relay/src/{turn,turn_handlers,signal,session,checks,config,main,admin}.rs`, `relay/src/admin_ui.html` | edit | R22 |
| `relay/tests/limits.rs` | create | |

**Edit instructions**

1. `Limits::for_role(Role)` gives the values of requirement 14; the settings of its last column set both columns when given, `PUBLIC_…` with the same name only the second.
2. `Bucket{rate, size, level, at}` with a clock passed in; `take(bytes) -> bool`. One for each mark and direction, one for the server and direction. The packet is taken from both or from neither.
3. The mark comes from the TURN username. A credential that the operator's `TURN_SECRET` made without a mark counts under its whole username.
4. Allocations are counted by mark over UDP and WebSocket together; above the limit `486`. `turn_max_allocations` stays above it.
5. `Usage`: add on each passed packet, in memory; written every 60 s and at the end; loaded at the start; a new UTC month moves `marks` to `before`. A failed write is logged once an hour and stops nothing.
6. At 100 % of the month: allocations of the mark end, `limit` to its sessions. The same for `MONTH_GB` with `what` = `server`.
7. Connections: by mark after `welcome`, the oldest one gives way; 30 for an address (`client_ip`), the thirty-first is refused with 429; no `prove` within 10 s: closed.
8. `/admin` shows for each mark the role, this month's bytes and open allocations, without an address.
9. Tests with a false clock: 20 Mbit/s holds within 5 % over 10 s; two allocations of one device share a bucket; two devices do not; the ninth allocation is refused and another device's first is not; the month ends and begins; restart keeps the bytes; an address with 31 connections.

**Do not touch** — the limits of the mailbox (R19).

**Verification** — `RELAY_TEST`; a run of 256 allocations with 200 Mbit/s in all costs under one core: measured with `relay/tests/limits.rs::cost` (ignored by default) and written into `changes.md`.

**Line cap** — `limits.rs` ~340. **Context Sync** — `relay/CONTEXT.md`.

---

## Slice 5 — Knocks through the server

**Files** — `relay/src/posts.rs` (create: `PostHub`), `relay/src/{session,signal_msg,lib}.rs` (edit: `Listen`, `Post`), `relay/tests/posts.rs` (create).

**Edit instructions**

1. `PostHub`: key → at most 8 outboxes, connection → at most 2 keys. `listen` replaces what the connection had. Both need `welcome`.
2. `post`: `to` 64 hex digits, `data` base64 of 1 to 4096 bytes, else `invalid`; 60 a minute for each mark, else `rate limited`. Given only where `Outbox::room` says yes. `post_ok` counts the outboxes.
3. Nothing is stored, logged, or shown in `/admin`.
4. Tests: two devices; two that listen to one key; a stranger; 61 posts; a connection that ends leaves no key behind.

**Do not touch** — the mailbox.

**Verification** — `RELAY_TEST`. **Line cap** — `posts.rs` ~130. **Context Sync** — `relay/CONTEXT.md`.

---

## Slice 6 — TURN inside a WebSocket

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `relay/src/client.rs` | create | `ClientId`, `Reply` |
| `relay/src/tunnel.rs` | create | `tunnel_handler` for `/relay` |
| `relay/src/{turn,turn_handlers,turn_auth}.rs` | edit | `client_addr: SocketAddr` → `ClientId`, `socket` → `Reply` |
| `relay/src/{lib,main,config,checks}.rs` | edit | route; `PUBLIC_URL`; `"wss"` in the answer to `turn` |
| `relay/tests/tunnel.rs` | create | |

**Edit instructions**

1. `enum ClientId { Udp(SocketAddr), Tunnel(u64) }`, `Hash + Eq`; `enum Reply { Udp(Arc<UdpSocket>, SocketAddr), Tunnel(mpsc::Sender<Bytes>) }` with `send(&[u8])`. `AllocMap` is keyed by `ClientId`. `XOR-MAPPED-ADDRESS` for a tunnel is `client_ip` with port 0 replaced by 9.
2. `tunnel_handler`: binary messages of at most 1500 bytes go to the same dispatch as UDP packets; text closes. A channel of 256 KiB (`Semaphore` of bytes) to the writer; `try_acquire` failing drops the packet. When the connection ends its allocation ends.
3. No `Allocate` accepted within 10 s: closed. Counts as a connection of its address (Slice 4 item 7).
4. `PUBLIC_URL` (`https://host[:port]`, checked as `api_url` in R16): only with it `turn` for the own relay gets `"wss"`, and `welcome` the feature `wss`.
5. `TCP_NODELAY` is the web server's; ours is set on the listener.
6. Tests: allocate, permission, data both ways through the tunnel to a UDP peer; tunnel to tunnel through `Inside`; 1501 bytes; no allocate; a slow reader loses packets and does not grow; end of the connection ends the allocation.

**Do not touch** — the UDP path's bytes: `relay/tests/integration.rs` passes unchanged but for what Slice 2 removed.

**Verification** — `RELAY_TEST`; `docker run … caddy validate` of the guide's Caddyfile (Slice 20) is done there.

**Line cap** — `tunnel.rs` ~180, `client.rs` ~70. **Context Sync** — `relay/CONTEXT.md`.

---

## Slice 7 — Home relays under the same rules

**Files** — `relay/src/{edge,limits,main,relay_client}.rs`, `relay/tests/edge.rs`, `relay/CONTEXT.md`, `linux/src/util/gd_edge.{h,c}`, `linux/src/services/{gd_node_internal.h,gd_node.c,gd_node_wan.c,gd_node_page.c}`, `linux/tests/{test_edge,test_node,test_node_wan}.c`, `linux/CONTEXT.md`, `desktop/src/shared/{state,api}.ts`, `desktop/src/main/calls.ts`, `desktop/src/ui/settings/Node.tsx`, `desktop/src/ui/words/*.json` (via `.blocks/i18n-add.py`), `desktop/test/settings.test.tsx`, `desktop/CONTEXT.md`.

**Edit instructions**

1. `relay/src/limits.rs` (stay ≤ 500 lines): add `pub fn seed_server_bytes(&self, bytes: u64)` (sets `self.server_bytes`) and `pub fn server_month_used(&self) -> u64` (`self.maybe_roll(); self.server_bytes.load(Ordering::Relaxed)`).
2. `relay/src/edge.rs`: `EdgeIn::Start` gains `#[serde(default)] mbit: Option<u64>`, `month_gb: Option<u64>`, `used: Option<u64>` (defaults for older hosts: `base_config.max_mbit` (200), `200`, `0`). Build `LimitConfig` overriding `max_mbit = mbit.unwrap_or(base_config.max_mbit).max(1)` and `month_gb = month_gb.unwrap_or(200)`. Create `Arc::new(Limits::in_memory(limit_cfg, Role::Public))`, call `limits.seed_server_bytes(used.unwrap_or(0))`, attach `hooks.limits = Some(Arc::clone(&limits))` before `run_turn_server_with_hooks`. `EdgeOut::Stats` adds `month: u64` = `limits.server_month_used()`. Own public address (`ip` from `start`) stays in `cfg.node_public_ip` so `PeerRules` treats it as the server's address.
3. `relay/src/main.rs`: for `MODE=relay`, default `default_role` to `Role::Public` (`if config.mode == Mode::Relay || config.access == AccessMode::Public { Role::Public } else { Role::Own }`) and ensure `MODE=relay` wires `hooks.limits = Some(Arc::clone(&limits_store))` into `run_turn_server_with_hooks`.
4. `linux/` (`gd_edge.{h,c}`, `gd_node_internal.h`, `gd_node.c`, `gd_node_wan.c`, `gd_node_page.c`): `gd_edge_conf_t` adds `int mbit; int month_gb; uint64_t used;` emitted in the `start` JSON line. `gd_node_t` adds `int month_gb;` (50, 200 or 500, default 200, saved/loaded in `node.json`), plus `char month_ym[8]; uint64_t month_bytes; int64_t month_save_ms;` loaded from and atomically saved (0600) to `node/usage.json` (`{"v":1,"month":"YYYY-MM","bytes":<u64>}`), rolling to 0 on a new UTC month, updated from `stats.month`, saved every 60 s and on stop. `gd_node_wan.c` passes `mbit` (`check.uplink_mbps > 0 ? check.uplink_mbps : 200`), `month_gb`, and `month_bytes`. `gd_node_page.c` exposes `"monthGb"` and `"monthUsed"` in `services.node` and handles optional `"monthGb"` (50, 200 or 500) in `node/set`.
5. `desktop/` (`state.ts`, `api.ts`, `calls.ts`, `Node.tsx`, `words/*.json`, `settings.test.tsx`): add `export type NodeMonth = 50 | 200 | 500;`, optional `monthGb?: NodeMonth; monthUsed?: number;` on `NodeState`, `monthGb?: NodeMonth` on `nodeSet` (forwarded in `calls.ts`). In `Node.tsx`, add a `Choice` picker for 50, 200, 500 GB (default 200) titled `t('desk.nodeMonth')` ("At most each month"). Add `desk.nodeMonth` to all 8 languages via `.blocks/i18n-add.py`.
6. Tests: a private peer refused in `MODE=edge`; the month's end (`used >= month_gb * GB`) stops new allocations with `486`; an older host sending `start` without `mbit`/`month_gb`/`used` gets defaults (200 Mbit/s, 200 GB, 0 used) and `stats` includes `"month"`; Linux test verifying `start` emits `mbit`/`month_gb`/`used` and `usage.json` persists monthly bytes.

**Do not touch** — the check of R18 and who may offer.

**Verification** — `RELAY_TEST`; `LINUX_TEST`; `DESKTOP_TEST`; `python3 -I icm/_tools/check_caps.py` → `0 violations`. **Line cap** — `edge.rs` ≤ 420, `limits.rs` ≤ 500. **Context Sync** — `relay/CONTEXT.md`, `linux/CONTEXT.md`, `desktop/CONTEXT.md`.

---

## Slice 8 — TURN client in `shared/reach`

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `shared/reach/lo_turn.c` | create | `lo_net_relay_set`, `lo_net_relay_drop`, `lo_net_relay_at`, `lo_net_relay_allow`, `lo_turn_input`, `lo_turn_tick` |
| `shared/reach/lo_md5.c` | create | `lo_md5`, `lo_hmac_sha1` |
| `shared/reach/{lo_reach.h,lo_dht_nodes.c,lo_stun.c}` | edit | `lo_addr_t.via`; `lo_addr_same`; `ops.tunnel` |
| `shared/CMakeLists.txt`, `android/app/src/main/cpp/CMakeLists.txt`, `linux/CMakeLists.txt` | edit | sources |
| `linux/tests/test_reach_turn.c`, `linux/tests/fixtures/turn.json` | create | |

**Edit instructions**

1. `lo_addr_t` gets `uint8_t via` as last field: 0 direct, 1 or 2 the relay slot. `lo_addr_same` compares it. It is never put on a wire; every place that writes an address writes ip and port only (check: `grep -n "sizeof(lo_addr_t)\|memcpy(.*addr" shared linux android/app/src/main/cpp`).
2. One internal `lo_send(net, to, data, len)` takes the place of every direct `ops.send` in `lo_stream.c`, `lo_meet.c`: `via` 0 → `ops.send`; else ChannelData when a channel is bound, else a Send indication, to the relay of the slot.
3. `bool lo_net_relay_set(net, slot, const lo_relay_t *)`, `lo_relay_t` = `{lo_addr_t server; bool tunnel; char user[96], pass[128];}`. State: ask, 401 with realm and nonce, allocate for 600 s, refresh at half time, permissions every 4 min, channels every 8 min for peers with more than 32 packets; 438 takes the new nonce; 441, 437 → allocate anew; 486, 403 → `failed` with the code. Questions are repeated after 250, 500, 1000, 2000 ms, then `lost`.
4. `ops.relay(user, slot, event, code)`: `ready`, `lost`, `refused`. `ops.tunnel(user, slot, data, len)`: a packet for the WebSocket; `lo_net_tunnel_input(net, slot, data, len, now)` the way back.
5. Input: packets from the server's address (or the tunnel) that are STUN or ChannelData go to `lo_turn_input`; Data indications and ChannelData come out as `lo_net_input` from `{peer, via = slot}`. An address that is not allowed is dropped.
6. A keep-alive to the relay every 20 s over UDP, 4 min through the tunnel.
7. Tests: MD5 and HMAC vectors of RFC 1321 and 2202; `turn.json` with the message of RFC 5769 §2.4; against a small TURN server in the test: allocate, 401, 438, refresh, permission, channel, loss of every second packet, `lost` after the last repeat, both slots at once; a wrong `MESSAGE-INTEGRITY` in an answer is ignored; fuzz of 100 000 random packets under ASan.

**Do not touch** — DHT and STUN packets never go through a relay.

**Verification** — `LINUX_TEST`; `ctest -R '^test_reach'`; the test once more built with `-fsanitize=address,undefined`.

**Line cap** — `lo_turn.c` ~470, `lo_md5.c` ~130, `lo_reach.h` (341) ≤ 400. Layer: no socket, no thread, no clock of its own. **Context Sync** — `shared/CONTEXT.md`.

---

## Slice 9 — Several ways for one stream

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `shared/reach/lo_ways.c` | create | `lo_way_t`, `lo_stream_ways`, `lo_ways_input`, `lo_ways_tick` |
| `shared/reach/{lo_stream,lo_meet,lo_record}.c`, `lo_reach.h` | edit | `peer` → `way[4]`; `w`, `l`, `ways`; meeting with a relay |
| `linux/tests/test_reach_ways.c` | create | |

**Edit instructions**

1. `lo_way_t` = `{lo_addr_t at; int64_t heard, asked; uint8_t good, bad; bool ok;}`. `lo_stream_t` gets `lo_way_t way[4]; uint8_t on; bool many;`. `output` and `send_extra` send to `way[on]`; `lo_stream_input` takes packets from any way with `ok`.
2. `many` only when both records had `"w":1`. Without it a stream keeps its one address: the way it is with older devices.
3. The meeting: `LO1` to addresses with `via` 0 at once; to those of the relay, and through our own relay to the public addresses of the other side, after 3 s. An `LO1` that comes with `via` ≠ 0 in the first 3 s is kept and answered then. The first direct one wins at any time before the stream stands.
4. `lo_ways` as R24, "To a direct way" and "To a relay". `ops.want_way(user, stream)`: no way is left; the host sends `ways`.
5. After a move: `rx_srtt` and `low_ms` begin anew and the window goes to `WND_START`, so that a slow way after a quick one is not flooded.
6. `lo_record`: `w` and `l` are read when they are there and otherwise 0; `lo_net_knock_open` gives `ways` only with a known `l`, 10 a minute beside the 10 of knocks.
7. `size_t lo_stream_way(const lo_stream_t *, lo_addr_t *at)`: the present way, for the screens.
8. Tests, with a network in memory that can lose, delay and block: direct within 3 s; relay after 3 s; relay to direct in the middle of 5 MiB and back, byte for byte; both sides move at once; the relay dies and a second takes over; `LO2` with a wrong `n` changes nothing; an old peer (no `w`) over the relay; `use` for a way that never answered is ignored.

**Do not touch** — the numbers of KCP and the pacing of 3.4.

**Verification** — `LINUX_TEST`; both tests under ASan; `python3 .blocks/reach-vectors.py` → unchanged fixtures.

**Line cap** — `lo_ways.c` ~300, `lo_stream.c` (244) ≤ 300. **Context Sync** — `shared/CONTEXT.md`.

---

## Slice 10 — Linux: link over the relay

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/net/gd_net_relay.c` | create | `gd_net_relay_tick`, `gd_net_relay_need`, `gd_net_relay_event` |
| `linux/src/net/{gd_net.c,gd_net.h,gd_net_link.c,gd_net_send.c,gd_net_people.c}` | edit | `ep` with the relay; permissions; `ways` |
| `linux/src/net/gd_net_ws.c` | edit | binary messages; `gd_net_ws_send_data`, a callback with the opcode |
| `linux/src/net/gd_dir_turn.{c,h}` | edit | `wss`; credentials also for the link |
| `linux/tests/{test_net,test_net_relay}.c` | edit, create | |

**Edit instructions**

1. `gd_net_relay_need(net)`: wanted when a target is wanted without a route, or a knock came. Credentials from `gd_dir_turn` for the two relays with the least median; slot 1 the first, slot 2 only when slot 1 is `lost` or the link asks for another.
2. UDP or tunnel: three STUN questions to the relay without an answer → `tunnel` with `wss` when there is one; again UDP after 10 min and when `addresses()` sees a change.
3. The tunnel's WebSocket is one more entry in the poll set of `gd_net_main`; `gd_net_ws` gets binary messages (opcode 2) and tells the opcode; Nostr and the directory go on refusing them.
4. `gd_net_endpoints`: the relayed address last; with six own addresses the last local one gives way. `send_record` sets `w`.
5. `knock()` waits up to 1 s for `ready`. `gd_net_people_heard`, and `gd_net_link_meet`: `lo_net_relay_allow` for every public `ep`.
6. `want_way` → a record `ways` through `gd_net_post`. `heard` of `ways` → `lo_stream_ways` of the link with `l`.
7. State of `services.net`: `"relay":{"state":"off"|"ready"|"lost"|"refused","tunnel":bool,"why":""|"month"|"allocations"|"server","till"}`; for each link `"way":"direct"|"relay"|"relay443"`. The route word of R10 gets `relay`, given only when the link's way is one; older pages treat it as "".
8. Tests: with fakes for the directory and a TURN server in the test: the order direct, relay; no `wss` and UDP blocked → no relay, chat only; `refused` with `month` shows `till`.

**Do not touch** — `tr_reach`, the services, TLS: they see no difference.

**Verification** — `LINUX_TEST`; `HOOKS_BUILD`; `net-e2e` in the container → `"ok": true` (nothing of the old ways changed).

**Line cap** — `gd_net_relay.c` ~300; `gd_net.c` (415) ≤ 450; `gd_net_ws.c` (414) ≤ 450. **Context Sync** — `linux/CONTEXT.md`.

---

## Slice 11 — Linux: servers, knocks, own server

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/net/gd_login.{c,h}` | create | the handshake of R16 and `enter`, moved out of `gd_dir.c` |
| `linux/src/net/gd_posts.{c,h}` | create | up to 2 further servers; `listen`, `post` on all |
| `linux/src/net/gd_servers.{c,h}` | create | `servers.json`; order; add, remove; `people_*`, `invite` |
| `linux/src/net/{gd_dir,gd_masters,gd_net_send,gd_net_people,gd_net_page}.c` | edit | order; knocks to all; actions |
| `linux/src/nearby/tr_nearby_friend_service.c`, `linux/src/cli_commands.c` | edit | `servers` in `card`; `ghostdesk server` |
| `linux/tests/{test_servers,test_masters}.c` | create, edit | |

**Edit instructions**

1. `servers.json` (0600): `{"v":1,"servers":[{"id","signal_url","api_url","region","by":""|person,"code":string?,"friends":bool}]}`, at most 8. `code` is wiped once `welcome` came.
2. Order as R23. `not allowed` → the server is `private` in the state and is asked again after an hour or by hand; `next_master` goes on.
3. `gd_net_post` for a knock, `here` or `ways` also goes to `gd_posts_send` and to the directory's connection. `posted` goes to `gd_net_people_heard` as an event of Nostr does; the check for repeated knocks in `lo_net_knock_open` drops the second copy.
4. `look()`: with a connected server `looked` is true at once.
5. Own server: after `welcome` with role `owner` or `own`, and at each change of the own devices or friends, `people_set` with own ids and, when `friends` is on, the devices on the friends' cards; not more than once in 10 s.
6. Page actions `net/server-add {"link"}`, `server-remove {"id"}`, `server-friends {"id","on"}`, `server-people {"id"}`, `server-invite {"id","uses","days"}`, `server-uninvite`, `server-drop {"id","device"}`. A link whose host is an address of a private network is refused unless it is a test build.
7. CLI: `ghostdesk server add <link>|list|remove <id>|invite <id>|people <id>`.
8. Tests: order; private server and next; own lists sent and changed; `servers` from a friend kept with `by` and gone with the friendship; the same knock over three ways is answered once.

**Do not touch** — `masters.json` and its header; who counts as own or friend.

**Verification** — `LINUX_TEST`.

**Line cap** — `gd_servers.c` ~380, `gd_posts.c` ~220, `gd_login.c` ~160; `gd_dir.c` (476) falls below 420. **Context Sync** — `linux/CONTEXT.md`.

---

## Slice 12 — Android: client of a master

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/master/Masters.kt` | create | list: compiled asset, cached fetch, own servers (R16, R23) |
| `A/master/MasterLink.kt` | create | login, `enter`, `ping`, messages |
| `A/master/MasterHub.kt` | create | source and up to 2 more; directory; `listen`, `post`; state |
| `A/reach/{RelayClient,NetHub,NetHost,NetWire,NetPeople}.kt` | edit | binary frames; `post` to all; the plan |
| `android/app/build.gradle.kts` | edit | `relay/masters.json` as an asset at build time |
| `AT/{MastersTest,MasterHubTest}.kt` | create | |

**Edit instructions**

1. The rules of R16 for the list are those of `gd_masters.c`; the test reads the same cases from `linux/tests/fixtures/masters-cases.json`, which this slice makes from `test_masters.c`.
2. `MasterLink` uses `RelayClient` with text messages; the proof is signed with `NetHost.sign`. The master id signed is that **of the list**.
3. Directory: place from the time zone as R16, with the table of `zone1970.tab` reduced to `zone lat lon` in an asset (~7 KB); distance by STUN through `NetSocket` with `lo_rank` in JNI, and `probe`.
4. Plan: in front of the user source and others, ping 20 s; in the background with `running` one connection, ping 4 min, no distances; on mobile data the same as in the background. Off with `internet`.
5. `servers.json`, `people_set`, `invite` and the rest as Slice 11 items 1 to 6.
6. `NetPeople`: knocks go to servers too; no waiting for the DHT when a server is connected; `RelayClient` gives binary messages to who asked for them.
7. State: `MasterState(servers: List<ServerState>, source, relays, caches)`.
8. Tests against a fake server: login, wrong nonce, `not allowed` and next, one connection in the background, a list that breaks each rule.

**Do not touch** — Nostr and DHT: they go on beside it.

**Verification** — `ANDROID_TEST`.

**Line cap** — `MasterHub.kt` ~380, `MasterLink.kt` ~180, `Masters.kt` ~200, `NetHub.kt` ≤ 400. **Context Sync** — `android/CONTEXT.md`.

---

## Slice 13 — Android: mailbox

**Files** — `A/master/MasterJobs.kt` (create), `A/chat/ChatMail.kt`, `A/reach/NetHost.kt` (edit), `AT/{MasterJobsTest,MailTest}.kt` (create, edit).

**Edit instructions**

1. Give, take and done of R19 as `gd_dir_jobs.c`: parts of 32 768 bytes, one give at a time, 5 MiB and 200 jobs, `job_put` to the three nearest caching nodes.
2. `ChatMail`: R8 step 3 in the form of R19: after 30 s, or 10 s without a node in reach, to the caching nodes **and**, up to 45 KiB, through Nostr. `kept` shows as `held`.
3. `jobs` after `welcome` and later: fetched, handed to `chat.receiveRelayed`, `job_done` signed as R7.
4. In the background a job that comes shows its notification as a message over Nostr does.
5. Tests: a message with a 700 KB picture given by a phone and taken by a fake computer, and the other way; `limit`; taken twice is shown once; an unknown writer goes the present way.

**Do not touch** — `ChatMailSeal`.

**Verification** — `ANDROID_TEST`; `net-e2e --android` in the container. **Line cap** — `MasterJobs.kt` ~280. **Context Sync** — `android/CONTEXT.md`.

---

## Slice 14 — Android: link over the relay

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/cpp/lo_jni_relay.c` | create | `relaySet`, `relayDrop`, `relayAt`, `relayAllow`, `tunnelInput`, `streamWays`, `streamWay` |
| `android/app/src/main/cpp/{lo_jni_net.h,lo_jni_net.c,lo_jni_wire.c,CMakeLists.txt}` | edit | `PACK_LEN` 442 → 451 (`w` + `l`); shared ctx helpers; `lo_jni_relay.c` in `add_library`; callbacks `relay`, `tunnel`, `wantWay` |
| `A/master/MasterTurn.kt` | create | TURN credential fetching/caching by least-median relay + `wss` + `limit` forwarding |
| `A/master/MasterHub.kt` | edit | minimal wiring to own `MasterTurn`, route `turn`/`limit`, expose TURN creds/limit state |
| `A/reach/{ReachNative,NetHub,NetPeople,NetSocket,NetWire}.kt` | edit | JNI calls; `NetWire.endpoints()` puts relayed address last (evicting last local when 6 exist); `w`, `l`, `ways` |
| `A/reach/NetRelay.kt` | create | as `gd_net_relay.c` |
| `A/ui/hub/HubDevices.kt`, `A/nearby/NearbyDiscovery.kt` | edit | `NearbyRoute.relay: ""|"relay"|"relay443"`, `wayName`, `wayRank` |
| `AT/{NetTest,NetRelayTest,HubDevicesTest}.kt` | edit, create | |

**Edit instructions**

1. JNI: addresses stay 6 bytes; a slot byte goes beside them. `PACK_LEN` 442 → 451 for `w` (1 byte) and `l` (8 bytes). Callbacks `relay(slot, event, code)`, `tunnel(slot, data)`, `wantWay(token)`. Split relay JNI methods into `lo_jni_relay.c` (added to `android/app/src/main/cpp/CMakeLists.txt`) so `lo_jni_net.c` stays ≤ 480 lines.
2. `MasterTurn.kt` (owned by `MasterHub.kt`) fetches/caches TURN credentials for the two relays with least median, tracks `wss`, and forwards `limit` messages (`month`/`allocations`/`server`/`till`). `NetRelay` follows Slice 10 items 1, 2, 4, 5 and 6; `NetWire.endpoints()` places the relayed address last (dropping the last local address when 6 own addresses exist). The tunnel is a `RelayClient` with binary messages.
3. A change of network (`NetHub.network`) no longer ends the links: the socket is opened anew, the relay slot is made anew, and every link with `many` asks for ways. Links without it end as now.
4. `wayName`: `Through a relay`, `Through a relay (port 443)`; `wayRank` between Internet and passing on.
5. In the background an allocation is made only when a knock came or something is sent.
6. Tests with the fakes of `NetTest`: Wi-Fi to mobile data in the middle of 3 MiB; UDP blocked; an old peer.

**Do not touch** — `ReachService`, `ReachStreams`.

**Verification** — `ANDROID_TEST`; the interop test of `NearbyInteropTest.internet` (build host `liblo.so` and Gradle test classes on the host, then run in the offline container if namespaces are needed).

**Line cap** — `NetRelay.kt` ≤ 300; `MasterTurn.kt` ≤ 220; `MasterHub.kt` ≤ 500; `lo_jni_net.c` ≤ 480; `lo_jni_relay.c` ≤ 200; `NetSocket.kt` ≤ 400. **Context Sync** — `android/CONTEXT.md`.

---

## Slice 15 — Relay for calls and live screens

**Files** — `A/call/{CallPeer,CallHub}.kt`, `A/live/LiveHub.kt`, `linux/src/services/gd_call_page.c`, `desktop/src/ui/call/peer.ts`, `AT/CallTest.kt`, `linux/tests/test_call.c`.

**Edit instructions**

1. Android: `iceServers(): List<IceServer>` = the two STUN servers and up to two TURN servers with credentials of `MasterHub`, in place of the constants `LIVE_STUN` and its twin in `CallHub`. Credentials are asked for when a call or a look begins; a call does not wait for them longer than 1 s.
2. TURN is given over UDP only. When the relay is reached through the tunnel the list has no TURN server and the bridge of R9 is used: `gd_call_ch_reach` and `ch_reach` are true for a link over the relay, because the channel runs over `reach`. A test holds this fast.
3. With a link over the relay the picture's upper rate is 3 Mbit/s, through port 443 1.5 Mbit/s and 15 pictures a second at 854.
4. Linux: `gd_call_state` gives TURN only when `gd_net` did not have to use the tunnel.

**Do not touch** — signalling, the three lines, the questions.

**Verification** — `ANDROID_TEST`; `LINUX_TEST`; `DESKTOP_TEST`. **Line cap** — all under 500. **Context Sync** — `android/CONTEXT.md`.

---

## Slice 16 — Android: page `Servers`

**Files** — `A/ui/settings/ServersPage.kt`, `A/ui/settings/ServerSheet.kt` (create), `A/ui/settings/SettingsTab.kt`, `A/ui/settings/SettingsPages.kt`, `A/ui/settings/InternetPage.kt`, `A/AppRoutes.kt`, `A/AppNav.kt`, `A/ui/qr/QrShowScreen.kt`, `A/ui/qr/QrScanScreen.kt`, `A/MainActivity.kt`, `A/master/Masters.kt`, `A/master/MasterTurn.kt`, `A/master/MasterHub.kt`, `A/reach/NetHub.kt`, `A/reach/NetHost.kt`, `A/ui/hub/HubScreen.kt` (edit), `AT/ServersTest.kt` (create), `android/app/src/androidTest/java/com/ghostdesk/android/Screens.kt` (edit), `icm/docs/ui-kit.md`, `android/CONTEXT.md`.

**Edit instructions**

1. `Settings → Over the internet → Servers`: add `SettingsPage.Servers` via `SettingsTab.kt` / `SettingsPages.kt` / `InternetPage.kt` / `AppRoutes.kt` / `AppNav.kt`. Rows in the order used: name (`id · region`), state (`Connected`, `Private`, `Not reachable`, `Month used up until {date}`), and for a friend's server `From {name}`. Add per-server `"month"` state + `limitTill` on `ServerState` in `Masters.kt`/`MasterTurn.kt`/`MasterHub.kt` (keep `MasterHub.kt` ≤ 500 lines — currently 499, so keep helpers in `Masters.kt`/`MasterTurn.kt`).
2. `Add a server`: paste or scan a `lightsout://server` link (`QrScanScreen.kt` and `MainActivity.kt` deep-link routing). Before it is stored a question shows the host: `Add {host}?` / `This server will see your internet address and which of your devices and friends you connect to. It cannot read anything.`
3. An owned server opens `ServerSheet`: `{used} of {limit} this month`, switch `My friends may use it`, people with their use, `Invite somebody` (uses, days; the link as QR code and `Copy`), `Remove {name}`. Promote `QrPicture` in `A/ui/qr/QrShowScreen.kt` from `private` to `internal` so `ServerSheet.kt` reuses it directly (no copy; update `icm/docs/ui-kit.md`).
4. `What a server sees`: the text of requirement 22, whole.
5. A notice on the Devices page (`HubScreen.kt`, backed by reactive relay-limit state on `NetHub.kt`/`NetHost.kt`) only when a limit ends something: `Your server's traffic for this month is used up. Direct connections still work.`

**UI** — Sibling: `ui/settings/InternetPage.kt` · Recipe: Settings, Sheet · Components: `PageBar`, `SettingsCard`, `CardLine`, `SettingSwitchRow`, `PageRow`, `AppSheet`, `ActionRow`, `QrPicture`, `GhostState` (`CALM`, `No server yet`, `Without one, some networks allow messages only.`).

**Do not touch** — the relay list of Nostr.

**Verification** — `ANDROID_TEST`; `UI_CHECK`: list, empty, private, month, sheet, question; 200 % type; both themes.

**Line cap** — `ServersPage.kt` ≤ 260, `ServerSheet.kt` ≤ 260, `MasterHub.kt` ≤ 500, all edited files ≤ 500. **Context Sync** — `icm/docs/ui-kit.md`, `android/CONTEXT.md`.

---

## Slice 17 — Desktop: page `Servers`

**Files** — `desktop/src/ui/settings/{Servers,ServerPeople}.tsx` (create), `desktop/src/ui/settings/{Internet,Directory,Settings}.tsx`, `desktop/src/ui/nav.ts`, `desktop/src/shared/{state,api}.ts`, `desktop/src/main/{calls,window}.ts`, `desktop/src/ui/shell/Shell.tsx`, `desktop/src/ui/devices/{DeviceList.tsx,deviceModel.ts}`, `desktop/src/ui/i18n.ts`, `desktop/src/ui/words/*.json`, `desktop/src/ui/words/extra/*.json`, `.blocks/i18n-add.py`, `linux/src/net/gd_net_page.c` (edit), `desktop/test/settings.test.tsx`, `desktop/CONTEXT.md`.

**Edit instructions**

1. The content of Slice 16 items 1 to 5. Route `Settings → Over the internet → Servers` via `Internet.tsx`/`Settings.tsx`/`nav.ts`; `Directory.tsx` stays and moves below, as `What this computer uses now`. In `Servers.tsx`, show `Month used up until {date}` when either `server.state === 'month'` or (`services.net.relay?.why === 'month'` and the server is the active `directory.source.id`), using `server.limitTill ?? relay.till`.
2. Add server state types and `HostCalls` (`serverAdd`, `serverRemove`, `serverFriends`, `serverPeople`, `serverInvite`, `serverUninvite`, `serverDrop`) in `desktop/src/shared/{state,api}.ts` and builders in `desktop/src/main/calls.ts`. Forward `lightsout://server` links in `window.ts` and route them in `Shell.tsx` to the `Add {host}?` confirmation dialog instead of `<AddPerson>`.
3. In `DeviceList.tsx`, show the Devices-page monthly-limit notice when `services.net?.relay?.why === 'month'`; in `deviceModel.ts`, handle route words `relay`/`relay443`.
4. In `linux/src/net/gd_net_page.c`, on `net/server-invite` response, include `"link"` (`lightsout://server?v=1&u=<percent-encoded>&c=<code>`) and QR `"rows"` via `miniqr_encode`, matching `gd_net_invite.c`.
5. Keys and English (add all 8 languages via `.blocks/i18n-add.py`): `desk.servers` = "Servers", `desk.serverAdd` = "Add a server", `desk.serverAsk` = "Add {host}?", `desk.serverAskText`, `desk.serverSees`, `desk.serverSeesText` = the texts of Slice 16; `desk.serverPrivate` = "Private", `desk.serverMonth` = "Month used up until {date}", `desk.serverFriends` = "My friends may use it", `desk.serverInvite` = "Invite somebody", `desk.wayRelay` = "Through a relay", `desk.wayRelay443` = "Through a relay (port 443)".

**UI** — Sibling: `settings/Internet.tsx` · Recipe: Settings · Components: `Card`, `Row`, `SwitchRow`, `Dialog`, `Sheet`, `QrCode`, `.progress`, `Empty`.

**Do not touch** — `Node.tsx`.

**Verification** — `DESKTOP_TEST`; `LINUX_TEST` (for `gd_net_page.c`); `UI_CHECK` (`check_ui.py` + desktop shots at both sizes, also in German if display/Xvfb available); `python3 -I icm/_tools/check_caps.py` → `0 violations`. **Line cap** — each ≤ 220 (`gd_net_page.c` ≤ 500). **Context Sync** — `desktop/CONTEXT.md`.

---

## Slice 18 — End to end: strict, blocked, lost, direct

**Files** — `.blocks/link-e2e.py` (create, on `RelayWorld` of `relay-e2e.py`; `.blocks/link_world.py` ≤ 260 lines to share the symmetric-NAT/TLS-443 relay world with Slice 19), `android/app/src/test/java/com/ghostdesk/android/RelayInteropTest.kt` (create, method `relay` — separate from 499-line `NearbyInteropTest.kt`), `linux/src/services/{gd_remote_internal.h,gd_remote.c,gd_remote_page.c,gd_call.c}` (edit), `shared/reach/{lo_turn.c,lo_ways.c,lo_stream.c}` (edit: bugfixes caught by `link-e2e`), `linux/src/net/{gd_net_relay.c,gd_net_people.c}` (edit: bugfixes caught by `link-e2e`), `.blocks/INDEX.md`, `.github/workflows/ci.yml`.

**Edit instructions**

0. Bugfixes already identified by `link-e2e` (also keep `lo_turn.c`, `lo_ways.c`, `lo_stream.c`, `gd_net_relay.c`, `gd_net_people.c` ≤ 500 lines):
   - `linux/src/services/gd_call.c`: in `gd_call_can_ring()`, under `#ifdef GHOSTDESK_HEADLESS_ONLY`, allow `GHOSTDESK_TEST_CALL` when `TR_NEARBY_TEST_HOOKS` is defined (`#ifdef TR_NEARBY_TEST_HOOKS \n if (getenv("GHOSTDESK_TEST_CALL")) return true; \n #endif`). Set `host.env["GHOSTDESK_TEST_CALL"] = "1"` in `LinkWorld.home()`.
   - `shared/reach/lo_turn.c`: add `uint16_t chan_port;` to `lo_tpeer_t` (set in `maybe_bind_chan`); in `lo_send()` use ChannelData only when `chan_ok && chan && chan_port == to->port` (else clear `chan_ok`/`chan` and use Send Indication); in `lo_turn_input()` ChannelData receive pass `s->peers[i].chan_port` to `deliver_peer`.
   - `shared/reach/lo_ways.c`: track `want_use` per way; on `LO2_USE` if `ok` switch immediately, else record `want_use` and ensure probing is active (still ignoring ways that never answer `LO2_ASK`); on `LO2_BACK` (setting `ok = true`) switch immediately if `want_use` is set (`switch_way(net, s, wi, false)`). In `send_at()` send direct `net->outside` only (do NOT put TURN relayed addresses in direct-upgrade `LO2_AT` probes).
   - `shared/reach/lo_stream.c`: in `lo_stream_reset_pace(s)`, also walk `s->kcp->snd_buf` (`IKCPSEG` queue) and reset `seg->rto = s->kcp->rx_minrto; seg->resendts = (IUINT32)s->net->now;` then call `ikcp_flush(s->kcp)`.
   - `linux/src/net/gd_net_people.c`: in `"ways"` handler, after `gd_net_relay_allow_eps`, pass both `r.ep` (`via = 0`) and (when `net->relay.slot > 0`) copies of public `r.ep` with `via = (uint8_t)net->relay.slot` to `lo_stream_ways`.
   - `linux/src/net/gd_net_relay.c`: in `gd_net_link_way()`, if `at.via == 0` check if `at.ip` matches any known relay IP (`r->cfg[k].server.ip` or `gd_dir` relays) and report `"relay"` rather than `"direct"`. When slot 1 fails (`LO_RELAY_LOST` or tunnel closed) and slot 2 is available (`r->have[1] && !r->failed_slot2`), set `r->retry_ms = 0` for immediate failover. When `r->slot == 2 && r->need_other`: drop slot 2, clear `r->failed_slot1`, and try slot 1 (or retry slot 2 if slot 1 is absent). When `r->slot == 0 && r->state != NET_RELAY_REFUSED && now >= r->retry_ms`: if `r->failed_slot1 && r->failed_slot2`, reset both to `false` so recovery succeeds when a killed relay comes back.
   - `.blocks/link_world.py` + `.blocks/link-e2e.py`: add `port_443=True` option on `LinkWorld` (used by `s_blocked`) where `master-1` serves `/ws` and `/relay` on port `443` (`masters.json` uses `wss://{ip}:443/ws` and `https://{ip}:443`, `relays=False`, no Nostr on other ports) so router counters show TCP 443 only (`tcp443 > 0`, `tcpother == 0`, `udpout == 0`).
   - Rebuild `HOOKS_BUILD` after the fixes (`RELAY_BIN` is already fresh from the previous pass unless `relay/` changed).
1. `World` with `symmetric=True`: every home router gives a new port to each destination and lets nothing new in. Before each story it is proven that no direct meeting works: a run without a server ends with `noway`.
2. `strict`: chat, a 40 MiB file, a folder listed and a file taken from it, `remote` opened and 100 packets arriving, a call opened with 500 datagrams each way through the bridge. The relay's bytes grow. A dump of the relay's traffic holds neither the message's text nor the file's first KiB.
3. `blocked`: the router of one side drops all UDP; then of both sides. The same as `strict` with a file of 10 MiB; the counters of the router show TCP 443 only.
4. `lost`: two relays; at 40 % of the file the used one is killed; the file ends with the same SHA-256, no byte range is sent twice beyond the window, the gap is at most 10 s. Then the last one is killed too: the file waits, a relay comes back, it goes on where it was.
5. `direct`: starts as `strict` with a running file; the routers change to the ordinary kind (`nft replace`); within 2 min the way is `direct`, the relay's bytes stand still, the file has not stopped for more than 2 s, the `remote` channel is the same one (same `chId`). Then strict again: back on the relay within 10 s.
6. `phone`: with `--android`, `RelayInteropTest.relay` against one host: file both ways, mailbox, knock through the server only (Nostr and DHT blocked), Wi-Fi to another network in between.
7. Every story ≤ 90 s, four at once.

**Do not touch** — the limits of present stories; `relay-e2e.py`.

**Verification** — run `python3 .blocks/link-e2e.py --bin linux/build-hooks/ghostdesk-cli --relay dist/relay/lightsout-relay` inside the offline privileged `alpine:3.22` container three times in a row → `"ok": true` all three times; `LINUX_TEST`; `ANDROID_TEST` (if changed); `python3 -I icm/_tools/check_caps.py` → `0 violations`. **Line cap** — `link-e2e.py` ≤ 480, `link_world.py` ≤ 260, `RelayInteropTest.kt` ≤ 260, all touched C files ≤ 500. **Context Sync** — `.blocks/INDEX.md`.

---

## Slice 19 — End to end: stranger, limits, private, old

**Files** — `.blocks/server-e2e.py` (create), `.blocks/relay-e2e.py` (edit: `ACCESS=public`, `ALLOW_PRIVATE_PEERS=1` in its server's settings), `.blocks/INDEX.md`, `ci.yml`.

**Edit instructions**

1. `stranger`: server `owner` with alice's devices and bob as a friend. A third host that proves its key gets `not allowed`; every message type, a self-made TURN credential, one that expired, bob's after bob was removed, and the tunnel without a credential are refused; the stranger's host stays usable over Nostr; alice and bob go on. An invitation lets it in once and not twice.
2. `limits`: 8 allocations and no ninth; a file at most at the speed of the setting ± 10 %; a second device is not slowed; a month of 20 MiB ends, the app's state says `month` with `till`, chat goes on.
3. `private`: a neighbour in `10.0.0.0/8` beside the relay with a packet counter; permission is refused and the counter stays 0; the same for port 22 of the relay's own address and for the metadata address `169.254.169.254`.
4. `old`: `--old-bin`, the 3.4.0 host from its release package. Old with new over the relay in both directions behind strict routers; two old ones on a 0.3.0 server have the directory and the mailbox; a new one on a 0.2.0 server (`--old-relay`) has the relay over UDP. Without the two options the story is `skipped`, and CI downloads both from the project's own release.
5. `quiet`: after all of it, the server's log has no address, no 16 or more hex digits, and no name.

**Verification** — all stories `"ok": true` with both options given; `skipped` is not a pass. **Line cap** — ≤ 420. **Context Sync** — `.blocks/INDEX.md`.

---

## Slice 20 — Deployment guide and image

**Files** — `relay/DEPLOY.md` (create), `relay/{README.md,docker-compose.yml,Caddyfile}` (edit, create), `relay/tests/guide.sh` (create).

**Edit instructions**

1. `DEPLOY.md`, word for word:

````markdown
# Your own Lightsout server

> **Use 0.3.0 or newer.** Versions up to 0.2.0 pass packets to private addresses beside the server, let in every device, and have no limit for a device. Do not put them on a public address.

You need a server with a public IPv4 address and a name that points to it (an `A` record; with Cloudflare "DNS only").

## Ports

| Port | For | Open to |
|---|---|---|
| TCP 80 | getting the certificate | everybody |
| TCP 443 | server, mailbox, and the relay where UDP is blocked | everybody |
| UDP 3478 | the relay | everybody |
| UDP 49160–49415 | the relay's connections | everybody |
| TCP 8080 | the program itself | **nobody**: only this machine |

Open them in the provider's firewall as well. Docker opens its ports past `ufw`; that is why 8080 is bound to 127.0.0.1 below.

## Settings: `.env`, readable by you only

```
NODE_PUBLIC_IP=your.server.ip
PUBLIC_URL=https://relay.example.com
MASTER_ID=home-1
NODE_REGION=eu
ACCESS=owner
SETUP_CODE=            # openssl rand -hex 16
ADMIN_TOKEN=           # openssl rand -hex 32
```

`docker compose up -d` starts the program and Caddy, which gets and renews the certificate.

## Make it yours

In the app: `Settings → Over the internet → Servers → Add a server`, with this link:

`lightsout://server?v=1&u=wss%3A%2F%2Frelay.example.com%2Fws&c=<SETUP_CODE>`

The first device that uses the code owns the server. Your other devices and your friends are let in by themselves. Then take `SETUP_CODE` out of `.env`.

## Who is let in

| `ACCESS` | Who | Use it for |
|---|---|---|
| `owner` (default) | your devices, and your friends unless you switch that off | almost everybody |
| `invite` | also whoever has an invitation of yours | a club, a family |
| `public` | every device | only if you want to serve strangers and pay for it |

## Limits

| | Yours and friends' | `public` | Setting |
|---|---|---|---|
| Speed of a device, each way | 20 Mbit/s | 4 | `DEVICE_MBIT` |
| Traffic of a device in a month | 50 GB | 5 | `DEVICE_MONTH_GB` |
| Relay connections of a device | 8 | 4 | `DEVICE_ALLOCATIONS` |
| The whole server in a month | 500 GB | 500 GB | `MONTH_GB` |
| The whole server at once | 200 Mbit/s | 200 | `MAX_MBIT` |

Your provider counts about twice what is counted here, because every byte comes in and goes out. Direct connections between devices cost nothing.

## What it sees, and what it does not

> **Your server can see** the internet address and the device ID of every connected device; which devices send each other a knock or leave a message; which addresses use the relay, when, for how long and how many bytes. With the owner's list it also knows which devices are yours and which are friends'.
> **It cannot see** names, messages, files, screens, sound, or what a connection is used for.
> **It keeps** the list of allowed devices, this month's and last month's byte counts, and sealed messages for up to 48 hours.
> **Its log has** none of this: no addresses, no device IDs, no names.

Caddy writes no access log unless you add `log` to its file. Do not add it.

## Check

`https://relay.example.com/healthz` says `"status":"ok"`. The app shows the server as `Connected`.

`/admin` is closed from outside. From your computer: `ssh -L 8080:127.0.0.1:8080 you@server`, then `http://127.0.0.1:8080/admin`.
````

2. `docker-compose.yml`: the program with `read_only`, `cap_drop: [ALL]`, `security_opt: [no-new-privileges:true]`, `restart: unless-stopped`, volume `data:/data`, `127.0.0.1:8080:8080`, `3478:3478/udp`, `49160-49415:49160-49415/udp`, `TRUST_PROXY=1`, `CACHE_DIR=/data`; Caddy by version **and** digest, with `network_mode: host` and volumes for `/data` and `/config`.
3. `Caddyfile`: `{$PUBLIC_HOST} { @admin path /admin /admin/* … respond @admin 404 … reverse_proxy 127.0.0.1:8080 }`.
4. The image for `linux/amd64` and `linux/arm64`. It is **built** here and published only at the gated step.
5. `guide.sh`: takes `DEPLOY.md`, `.env` with test values and a self-signed authority of Caddy (`local_certs`), starts both, and checks: `/healthz` over 443, `/admin` 404 over 443 and 401 on 127.0.0.1, `/ws` 101, a tunnel at `/relay`, STUN on 3478, 8080 not reachable on another address of this machine, the container runs as 10001 without capabilities.
6. The README keeps the table of settings, now with the new ones, and leads to `DEPLOY.md`; its `Public master` section goes.

**Do not touch** — `masters.json`.

**Verification** — `bash relay/tests/guide.sh` → `ok` for each line; `RELAY_TEST`. **Line cap** — `DEPLOY.md` ~110. **Context Sync** — `relay/CONTEXT.md`.

---

## Slice 21 — Features, site, history, all checks

**Files** — `icm/docs/{features.md,features/{devices,people,host}.md,history.md,site-coverage.json,ui-kit.md}`, `README.md`, `site/{index,features}.html`, `icm/_rules/11-stack-adapters.md` (ports, settings), every `CONTEXT.md` a slice named.

**Edit instructions**

1. What it does, what a server sees (requirement 22 whole), limits, what was tested and what was not. Correct the lines "There is no server of ours" and "zero relay account" where a relay is now possible.
2. Every suite once: `RELAY_TEST`, `LINUX_TEST`, `ANDROID_TEST` with `:app:minifyReleaseWithR8`, `DESKTOP_TEST`, the node tests, and `net-e2e`, `reach-e2e`, `nearby-e2e`, `fetch-e2e`, `relay-e2e`, `link-e2e`, `server-e2e`; `reach-e2e` alone, because `two-routers` timed out once beside two other suites.
3. `/security-review` of the run's diff, and every finding above "low" is fixed or written into `verify.md` with the reason.

**Verification** — all pass; `links.py`, `check_caps.py`, `check_icm.py` without violations; `UI_CHECK`.

**Do not touch** — `#latest`. **Line cap** — site pages ≤ 500. **Context Sync** — this slice.

---

## Final gated step (irreversible — fresh explicit approval required, one by one)

- [ ] Publish the image `fayalrafa/lightsout-relay:0.3.0` and `latest`.
- [ ] The owner starts it on the server with `ACCESS=owner`, by `DEPLOY.md`.
- [ ] On real networks: the Pixel on mobile data and this computer at home, then with UDP blocked on this computer's side: chat, 200 MB, folder, control, call, live screen; Wi-Fi to mobile data in the middle of a file; the friend's phone.
- [ ] From outside with the owner's leave: a stranger's key is refused, private peers are refused, only the four ports answer.
- [ ] Push to `main` and release 3.5.0, watch CI, update this computer and the Pixel.
- [ ] Only then, and only if the owner wants it for others: an entry in `masters.json`.

## Risks

- **Routers with several outside addresses** (some mobile networks): the relay lets through only the address it was told. The app then uses the tunnel, where the relay talks to the relay.
- **Speed on port 443**: two layers repeat lost packets. The bounded queue of R25 keeps the delay small; expected is a file at some Mbit/s and a screen at 15 pictures a second. Measured in Slice 18, not promised.
- **A friend's traffic** costs the owner. The limits hold it at 50 GB for each device, and the switch ends it.
- **Whoever runs a relay can cut or slow a link.** It cannot read or change it.
- **The new address mark `via`** in `lo_addr_t` touches old code. Slice 8 item 1 looks at every copy; the fixtures of `reach-vectors.py` must not change.
- **Battery of a phone**: one connection, a ping every 4 min. Compare a night before and after, by hand.
- **The mailbox and knocks tell a server who talks to whom.** That is said in the app before a server is added.
