# Master plan — Relay network: masters, caching, self-test, traffic

- Run slug: `relay-network` (the archive folder becomes `icm/_archive/runs/YYYY-MM-DD-relay-network/`)
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: approved 2026-12-29 (auto-proceed)

## Goal

Release 3.3.0 with `lightsout-relay` 0.2.0: hosts find masters, relays and caching nodes, sort them by measured distance, use them for calls and for messages to people who are away; a computer that passes a test may do this work, shows what it carries, and is taken off the list when it stops being reliable.

## Inputs read

- `relay/` (all sources, tests, Dockerfile), `shared/reach/{lo_reach.h,lo_stun.c}`, `shared/CMakeLists.txt`
- `linux/src/net/{gd_net.h,gd_net.c,gd_net_page.c,gd_net_ws.c,gd_net_people.c}`, `linux/src/services/{gd_node*.c,gd_node*.h,gd_mail.{h,c},gd_chat_mail.c,gd_call_page.c,gd_services.{h,c}}`, `linux/src/nearby/{tr_reach.h,tr_reach_pass.c}`, `linux/src/{cli_net.c,cli_node.c}`, `linux/include/tr_proc.h`, `linux/src/util/tr_curl.h`, `linux/tests/{test_node,test_net,test_mail}.c`, `linux/CMakeLists.txt`
- `desktop/src/shared/{api.ts,state.ts}`, `desktop/src/main/calls.ts`, `desktop/src/ui/settings/{Settings,Node,NodeLog,Internet,About}.tsx`, `desktop/src/ui/parts/{Row,Tabs}.tsx`, `desktop/test/{settings,words}.test.ts*`
- `.blocks/{net-e2e,net-fakes,i18n-add}.py`, `.github/workflows/{ci,release}.yml`, `linux/packaging/deb/*.sh`, `scripts/build-local-deb.sh`
- `icm/docs/{reach,ui-kit,features}.md`, `icm/_rules/{01,02,03,04,05,07,08,11,15}-*.md`

## How to read this plan

- Each executor reads `AGENTS.md`, its slice, the files the slice lists, and the contracts R16 to R19 in `icm/docs/reach.md` that the slice names (Slice 2 writes them there; they are read-only afterwards).
- Caps: 500 lines for every source file; a new file stays under 450. No file named here may gain a `cap-exception`.
- `relay/` is built and tested only in Docker (no `cargo` on this machine). `RELAY_TEST` below stands for `docker build --target test -f relay/Dockerfile relay`.
- `LINUX_BUILD` below stands for `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full`.
- Every new `.c` file under `linux/src/` goes into the list `TR_LINUX_SOURCES` in `linux/CMakeLists.txt` and into the test targets its slice names.
- **No test may contact GitHub, a public master, the real DHT, a real relay or a real STUN server.**
- Never log an address, name, device code, secret or credential. Code comments give the reason, not the history.
- Rollback, unless a slice says otherwise: `git checkout -- <changed files>` and `git clean -f <new files>`.
- Every slice also ends with `python3 -I icm/_tools/check_caps.py` → `0 violations`.

## Slice checklist

Executed top to bottom, one fresh subagent or session per slice (`icm/_rules/01-change-pipeline.md` §4).

**Part A — ground**
- [x] Slice 1 — Version 3.3.0, credits in packages
- [x] Slice 2 — Contracts, one list of masters

**Part B — the relay**
- [x] Slice 3 — Relay: proven devices, owned entries, directory
- [x] Slice 4 — Relay: mode `edge`, port range, flows
- [x] Slice 5 — Relay: challenges, eviction, tests for clients
- [x] Slice 6 — Relay: sealed jobs through the master
- [x] Slice 7 — Relay: caching server nodes, version 0.2.0
- [x] Slice 8 — Relay program in the Linux packages

**Part C — the host**
- [x] Slice 9 — Shared: distance probes and ranking
- [x] Slice 10 — Linux: list of masters, three tiers
- [x] Slice 11 — Linux: directory client, state, CLI
- [x] Slice 12 — Linux: 48 hours, 5 MiB, three nodes
- [x] Slice 13 — Linux: messages through a master
- [x] Slice 14 — Linux: edge child and self-test
- [x] Slice 15 — Linux: chores behind the test
- [x] Slice 16 — Linux: traffic list, relays for calls
- [x] Slice 17 — Isolated network test `relay-e2e`

**Part D — what people see**
- [x] Slice 18 — Desktop: relays, chores and the check
- [x] Slice 19 — Desktop: traffic
- [x] Slice 20 — Site, catalog, rules, full checks

## Slice 1 — Version 3.3.0, credits in packages

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts` | edit | version `3.3.0`; `GHOSTDESK_VERSION`; `versionName`, `versionCode` |
| `linux/packaging/deb/build-deb.sh`, `linux/packaging/deb/build-desktop-deb.sh` | edit | the `copyright` here-documents |
| `desktop/src/ui/settings/About.tsx`, `desktop/src/shared/api.ts`, `desktop/src/main/system.ts` | edit | `About`, `SystemCalls.openPage`, the map `PAGES` |
| `desktop/src/ui/words/*.json` | edit | `desk.basedOn` |
| `desktop/test/settings.test.tsx`, `site/index.html` | edit | one test; section `#next` |

**Edit instructions**

1. Set `3.3.0` in the four version files and `versionCode = 28`.
2. In both `copyright` here-documents, in every `Files:` paragraph that names `2026 Faycal Rafa`, add below it, aligned with the name: `2025-2026 Lewis Orton (TailRemote, https://github.com/LewisOrton/tailremote)`. In the paragraph of `resources/app/*` of the desktop script the holders are on one line: append `; Lewis Orton (TailRemote)`.
3. `SystemCalls.openPage`: the type becomes `'repository' | 'release' | 'licence' | 'credits'`; in `system.ts` the map `PAGES` gets `credits: 'https://github.com/faycalrafa/ghostdesk/blob/main/THIRD_PARTY_LICENSES.md'`. `main.ts` reads the map and stays as it is.
4. `About`: after the row `desk.licence` add `<Row icon="info" title={t('desk.basedOn')} text="TailRemote · Lewis Orton · AGPL-3.0" end={open} onClick={() => void act('openPage', 'credits')} />`.
5. Add `desk.basedOn` with `.blocks/i18n-add.py --after desk.licence`: en "Based on", zh-Hans "基于", zh-Hant "基於", ja "ベース", ko "기반", de "Basiert auf", fr "Basé sur", es "Basado en", pt "Baseado em".
6. Test: the About page contains `TailRemote` and `Lewis Orton`. In `site/index.html` add before "What's new" a section `<section id="next" data-after="3.2.1" …>` titled "Coming in the next release", with the classes of the section "What's new" and one `<li>`: "The About page names TailRemote by Lewis Orton, on which Lightsout is based."

**UI** — Sibling: `settings/About.tsx` · Recipe: Settings · Components: `Card`, `Row`, `Icon` (`external`). No new token.

**Do not touch** — source headers of ported files, `LICENSE`, `README.md`, `THIRD_PARTY_LICENSES.md` (done already).

**Verification**

```bash
node --experimental-default-type=module --test tests/version.test.mjs tests/site.test.mjs
(cd desktop && bun install --frozen-lockfile && bun run types && bun test)
bash -n linux/packaging/deb/build-deb.sh && bash -n linux/packaging/deb/build-desktop-deb.sh
```

Pass when: all exit 0. **Line cap** — `site/index.html` stays at or under 500 lines (477 now): the section may add at most 15. **Context Sync** — none.

## Slice 2 — Contracts, one list of masters

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `icm/docs/reach.md` | edit | R7 limits; new `## R16` to `## R19` |
| `relay/masters.json` | create | the canonical list |
| `linux/src/net/gd_masters_list.h` | create (generated) | `GD_MASTERS_BUILTIN` |
| `.blocks/masters-header.py`, `.blocks/INDEX.md` | create / edit | the generator; one index line |
| `tests/masters.test.mjs` | create | the list is valid, header equal |

**Edit instructions**

1. `relay/masters.json`: `{"version": 1, "updated_at": "2026-12-29", "masters": []}` with a line break at the end. Entries are added by the owner in the final step.
2. `.blocks/masters-header.py` with the header of the other blocks (name, summary, params `--json relay/masters.json --out linux/src/net/gd_masters_list.h --check`, effects, example). It validates the file by R16 and writes: `#pragma once`, the comment `/* Written by .blocks/masters-header.py from relay/masters.json. Do not edit. */`, and `#define GD_MASTERS_BUILTIN "<the JSON without spaces, as one C string literal>"`. `--check` compares and exits 1 with `{"error":"gd_masters_list.h is not up to date"}`. It prints `{"masters": N, "changed": bool}`.
3. `tests/masters.test.mjs`: runs the block with `--check` (exit 0), and checks against R16: version 1, at most 32 entries, unique ids, `signal_url` begins with `wss://`, `api_url` with `https://`, no host ends in `example.com`.
4. In R7 replace the limits: "7 days for each job" → "48 hours for each job, counted when it is first given"; "From one stranger 20 jobs and 5 MiB, from one friend 200 and 50 MiB; no limit for own devices but the storage" → "From one writer 5 MiB; from one stranger also 20 jobs, from anybody else 200"; in "Between nodes" add: "Since 3.3 a node answers `have` only with what is done: jobs are not copied between nodes, `get` is ignored, and a job is on at most 3 nodes."
5. Append the contracts below word for word.

```markdown
## R16 — Masters and the directory

- **List** `masters.json`: `{"version":1,"updated_at":"YYYY-MM-DD","masters":[{"id","signal_url","api_url","region","lat"?,"lon"?}]}`, at most 8000 bytes and 32 entries. `id` and `region`: 1 to 32 of `a-z 0-9 -`. `signal_url`: `wss://host[:port]/path`; `api_url`: `https://host[:port]`; no user, query or fragment. `lat` -90 to 90, `lon` -180 to 180. An entry that breaks a rule is skipped; another version or broken JSON drops the file.
- **Order**: the compiled list, then entries of the cached or fetched list whose `id` and `signal_url` are both new, then masters that the directory named (in memory only). It is the same on every device.
- **Fetch**: `https://raw.githubusercontent.com/faycalrafa/ghostdesk/main/relay/masters.json`, 4 s, HTTPS only, no redirect: when no master of the list answers (then at most every 10 min), else 60 s after the start and every 24 h. Cache: `~/.config/ghostdesk/relay-masters.json` (0600).
- **Choice**: in order, `GET <api_url>/healthz` (4 s; 200 and `"status":"ok"`), then the WebSocket and the handshake (5 s). The first that does both is the source of truth. It is dropped when the connection ends or nothing came for 45 s; then the search starts from the top. While it is not the first of the order, the earlier ones are tried every 10 min.
- **Messages**: JSON text, at most 64 KiB, field `type`. **Handshake**: client `{"type":"hello","v":1}` → `{"type":"nonce","master":id,"nonce":64 hex}` → `{"type":"prove","device":32 hex,"key":base64 P-256 point (65 bytes),"sig":base64}` → `{"type":"welcome","master":id,"region","open":bool}` or `{"type":"error","error":"not proved"}`. `sig`: the device key over `lightsout-master-v1\n` + master id + `\n` + nonce. The client signs the id **of its list**, never the one it was told, so that no master can pass a proof on. `device` is that of `key` (as in R7). A nonce is good once and for 30 s. `{"type":"ping"}` → `{"type":"pong"}`, every 20 s.
- **Directory**: `{"type":"directory","region"?,"lat"?,"lon"?}` → `{"type":"directory","source":{"id","region"},"masters":[entry of the list that is online],"relays":[N],"caches":[N],"total":{"relays":int,"caches":int}}`; `N` = `{"node_id","endpoint","region","capabilities":[…],"active_allocations":int,"reliability":0–100}`. At most 8 of each, ranked: same region first when no place is known, else distance; then load; then reliability, the higher first. `endpoint` is `""` for a node that only caches. Only nodes that passed a challenge (R17) are in it.
- **Place hint**: the client sends the coordinates that `/usr/share/zoneinfo/zone1970.tab` has for its own time zone, rounded to whole degrees; without them nothing. Its address is never looked up.
- **Distance**: relays by 3 STUN binding requests to `endpoint`; caching nodes by 3 × `{"type":"probe","node_id","n":int}` → the master passes `{"type":"probe","n","from":int}` to the node, which answers `{"type":"probe_ok","n","from"}`, and the client gets `{"type":"probe_ok","node_id","n"}`. 1500 ms; at most 8 nodes at a time; order: median, then load, then `node_id`; without an answer last and not used.
- **Relay for a client**: `{"type":"turn","node_id"}` → `{"type":"turn","node_id","urls":"turn:ip:port?transport=udp","username":"<expiry>:<first 16 hex of the device>","credential","ttl":3600}`; at most 10 a minute. The credential is made from the secret that the node gave the master (R17).

## R17 — Nodes and challenges

- **Register**, after `welcome` or with the operator's `auth_token`: `{"type":"register","node_id","endpoint"?,"region"?,"lat"?,"lon"?,"capabilities":["stun","turn","cache_node"],"active_allocations":int,"turn_secret"?}` → `{"type":"registered","node_id","state":"pending"}`. A proven device registers only under its own id; ids of 32 hex are refused to everybody else. With `SIGNAL_AUTH_TOKEN` set, devices are let in only with `OPEN_NODES=1`. An id that lives on another connection is refused with `node_id in use`. `heartbeat` (every 15 s) and `unregister` work only on the connection that registered. `endpoint` must be a public IPv4 address, needed for `stun` and `turn`.
- `turn_secret`: 32 random bytes in hex, new at each start of the node; sent only over `wss`. The operator's `TURN_SECRET` never leaves the node.
- **Challenge**: at registration, then every 60 s ± 20 %: `{"type":"challenge","id":16 hex,"txn":24 hex?,"store":base64 of 1024 random bytes?,"recall":16 hex?}` → `{"type":"challenge_ok","id","seen":bool,"sha":64 hex?}` within 5 s.
  - *relay*: the master sends a STUN binding request with `txn` to `endpoint` (3 times, 300 ms apart) from a new socket. It needs a right answer **from** `endpoint` and `seen` true: so nobody registers a foreign server. Then it allocates with credentials from `turn_secret`, allows its own outside address, sends 16 random bytes from a second socket to the relayed address, needs them back in a Data indication, and ends the allocation.
  - *cache*: `sha` is the SHA-256 of the block stored under `recall`, the `id` of the challenge before. The first challenge only stores. The block does not count for any limit.
- **Score** for each node and capability class (`relay`, `cache`): the last 10 results; `reliability` = passes in percent. Listed after the first pass (for `cache`: the first right recall). Three failures in a row, or at least 5 results and under 60 %: the class is taken off at once, `{"type":"evicted","class","reason","retry_after":s}`, and it may not come back for 10 min, doubling with each time to 24 h, by node id and by address. A day without one clears it.
- **Check of a client**: `{"type":"selftest","id":16 hex,"endpoints":["ip:port" × 3]}`, all of one public address → a binding request to each from a new socket, → `{"type":"selftest","id","reached":[bool × 3]}`; once in 60 s. `{"type":"speed","id"}` → `{"type":"speed_go","id"}` → 32 × `{"type":"speed_part","id","data":base64 of 32 768 bytes}` → `{"type":"speed","id","ms":int}`, first part to last; once in 10 min.

## R18 — Mode `edge` and the check

- `lightsout-relay` with `MODE=edge` is a STUN/TURN server without network connections of its own accord: no master, no HTTP. Everything else comes over its standard input and output, one JSON object a line.
- In: `{"t":"start","secret":hex,"ip":"public IPv4","port":3478,"min":49160,"max":49223}` first; `{"t":"expect","txn":24 hex}`; `{"t":"open","n":2}`. End of input: it ends with 0.
- Out: `{"t":"ready","port":int}` or `{"t":"failed","why":"port"}`; `{"t":"seen","txn"}` when a binding request with an expected `txn` came; `{"t":"opened","ports":[int, int]}`: two ports of the range that answer binding requests for 20 s; each second `{"t":"stats","allocations":int,"in":bytes,"out":bytes,"flows":[{"id":int,"user":str,"client":"ip:port","peer":"ip:port","in":bytes,"out":bytes,"age":s,"idle":s}]}`, at most 64 flows.
- **Check of a computer**, items `{"id","ok":bool,"value":str}` in this order:
  - `disk`: 8 MiB written, synced and read back in the node's folder at 5 MB/s or more, and free space of the storage limit + 1 GiB.
  - `memory`: `MemAvailable` 512 MiB or more.
  - `metered`: `nmcli` does not say that the connection is metered; without `nmcli` it passes.
  - `master`: 10 pings within 10 s, at least 9 answered, median 300 ms or less.
  - `uplink`: 1 Mbit/s or more for messages, 8 or more for the relay.
  - `program`: `lightsout-relay` is there and answers `ready`; 2 processors or more.
  - `ports`: `selftest` reached the main port and both opened ones.
- **Result**: `cache` needs `disk`, `memory`, `metered`, and with a known master also `master` and `uplink` 1. `relay` needs `cache`, `program`, `ports` and `uplink` 8. `tier`: `full` (both), `cache`, `none`. With no master in the list `cache` is given for devices in reach alone (`wan` false).
- It is kept in `node/check.json` with its time and public address. It is run again after 7 days, 10 min after the public address changed, after `evicted`, and by hand at most once in 60 s. The host refuses a chore that the last check does not give; a chore that is on goes off when a new check does not give it, with the log line `unfit`.

## R19 — Sealed jobs through a master

- Only between proven devices and nodes with `cache_node`. The master keeps an index in memory (`job`, `to`, `till`, `size`, `giver`, holders) and never the bytes, unless it is a node itself.
- **Give**: `{"type":"job_put","job","to":[1–64 device ids],"till":s,"size":int,"nodes":[1–3 node ids]}` → `{"type":"job_go","job"}`, then `{"type":"job_part","job","n":int,"data":base64 of at most 32 768 bytes}` in order from 0, `{"type":"job_end","job"}` → for each node that has it `{"type":"job_kept","job","node_id"}`, else `{"type":"job_no","job","why"}`; `why`: `limit` (5 MiB of this giver, or 200 jobs), `size` (over 1 200 000 bytes), `till` (over 48 h), `busy`, `nodes`, `done`, `invalid`. One at a time for each connection.
- **To the node**: `{"type":"store","job","to","till","size","giver"}`, `store_part`, `store_end` with the same fields → `{"type":"stored","job"}` or `{"type":"store_no","job","why":"full"|"limit"|"off"}`.
- **At most 3 holders**: the master refuses a fourth (`nodes`), also over several gives. A node that connects sends `{"type":"holding","jobs":[{"job","to","till","size","giver"}]}`, in parts of at most 200; for a job that has 3 others the answer is `{"type":"drop","job"}`.
- **Take**: after `welcome`, and when one comes: `{"type":"jobs","list":[{"job","size"}]}` for the proven device. `{"type":"job_get","job"}` → the master asks the holder with the best score `{"type":"fetch","job","req":int}` → `{"type":"fetched","job","req","n","data","last":bool}` or `{"type":"fetched","req","gone":true}` (then the next holder) → `{"type":"job_data","job","n","data","last"}`. Only a device of `to` may ask.
- **Done**: the receiver sends `{"type":"job_done","done":D}` (`D` of R7). The master checks the signature and that `by` is in `to`, sends `drop` to every holder and `job_done` to the giver, now or at its next `welcome`; it keeps `D` for 48 h, at most 10 000.
- The bytes waiting for one connection are at most 4 MiB; above that a give is `busy` and a take waits.
- **R8, step 3** becomes: 30 s without a `kept`, or at once after 10 s with no node in reach: the job goes to the 3 closest caching nodes other than this computer, **and**, up to 45 KiB, through Nostr as before (a phone is not at a master). A message that a node `kept` is not given again.
```

**Do not touch** — R1 to R6, R9 to R15.

**Verification**

```bash
python3 .blocks/masters-header.py --json relay/masters.json --out linux/src/net/gd_masters_list.h --check
node --experimental-default-type=module --test tests/masters.test.mjs
python3 -I icm/_tools/links.py
```

Pass when: `"changed": false` or exit 0, tests pass, 0 broken links. **Context Sync** — `icm/docs/reach.md` is the target.

## Slice 3 — Relay: proven devices, owned entries, directory

Contracts: R16 (messages, directory), R17 (register).

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `relay/Cargo.toml` | edit | `ring = "0.17"` (in the tree through rustls already) |
| `relay/src/identity.rs` | create | `device_of_key`, `verify_proof`, `verify_done`, `Nonces` |
| `relay/src/masters.rs` | create | `MasterEntry`, `parse_list`, `builtin`, `MasterWatch` |
| `relay/src/signal_msg.rs` | create | `ClientMsg` moved from `signal.rs`, and the new messages |
| `relay/src/session.rs` | create | `Session` (one connection: `conn_id: u64`, `proved: Option<String>`, `token_ok: bool`, `nodes: Option<String>`, `tx`) |
| `relay/src/signal.rs`, `relay/src/registry.rs`, `relay/src/config.rs`, `relay/src/lib.rs`, `relay/src/main.rs` | edit | see below |
| `relay/Dockerfile` | edit | `COPY masters.json ./` before each `cargo build` |
| `relay/tests/integration.rs`, `relay/tests/directory.rs` | edit / create | |

**Edit instructions**

1. `identity.rs`: `device_of_key(point: &[u8]) -> Option<String>`: the point must be 65 bytes and begin with `04`; the id is the first 16 bytes, in hex, of SHA-256 over the 26-byte SubjectPublicKeyInfo prefix (`30 59 30 13 06 07 2A 86 48 CE 3D 02 01 06 08 2A 86 48 CE 3D 03 01 07 03 42 00`) and the point. `verify_proof(master, nonce, device, key_b64, sig_b64) -> bool` and `verify_done(job, by, key_b64, at, sig_b64) -> bool` (text `lightsout-done-v1\n` + job + `\n` + at) use `ring::signature::ECDSA_P256_SHA256_ASN1`.
2. `config.rs`: `master_id` (`MASTER_ID`, else `node_id`), `open_nodes` (`OPEN_NODES` = `1`, else false), `trust_proxy` (`TRUST_PROXY` = `1`: the client address is the last entry of `X-Forwarded-For`), `allow_private_nodes` (false; true only in `test_default`).
3. `registry.rs`: `StoredNode` gets `conn_id: u64`, `turn_secret: Option<String>`, `listed_relay: bool`, `listed_cache: bool`, `score_relay: u8`, `score_cache: u8`; `NodeInfo` gets `reliability: u8` and never the secret. `upsert(reg, conn_id, ttl)` returns `Result<(), &'static str>` with `invalid`, `in use` (another live `conn_id`) or `private address`. `heartbeat` and `remove` take `conn_id` and refuse others. `directory(lat, lon, region) -> Directory` gives the lists of R16; the present sort stays the basis, with `reliability` descending added after the load. `MAX_CANDIDATES` becomes 16 for `GET /api/nodes/discover`, which gets the parameter `capability` and shows listed nodes only. `set_listed(node_id, class, listed, score)` is for Slice 5; until then `upsert` sets both to true, marked `// Slice 5 replaces this by the first pass`, and Slice 5 removes that line.
4. `signal.rs`: `handle_ws` keeps reading and dispatches to `Session` methods in `session.rs`. The handshake of R16; every other client message except `ping`, `join`, `signal`, `discover` and a `register` with the right `auth_token` needs `proved`, else `{"type":"error","error":"not proved"}`. The present behaviour without `SIGNAL_AUTH_TOKEN` stays for ids that are not 32 hex.
5. `masters.rs`: `builtin()` parses `include_str!("../masters.json")` by the rules of R16. `MasterWatch` connects every 60 s to each entry other than itself (`tokio-tungstenite`, 5 s), sends `ping`, and holds those that answered `pong` in the last 180 s for `directory`. `main.rs` starts it when the mode runs the signal part, and installs the `ring` provider of rustls in every mode.
6. Tests in `directory.rs`: a proof made with a key of `ring` is taken; one for another master id, an old nonce and a used nonce are refused; a second connection cannot take over, end or refresh a node of the first; a 32-hex id without a proof is refused; `directory` gives 8 of 12 relays in the order distance, load, reliability; a secret is in no answer (search the text); `parse_list` skips an `http://` entry, drops version 2, and cuts at 32.

**Do not touch** — `turn*.rs`, `stun_wire.rs`, `admin*`.

**Verification**: `docker build --target test -f relay/Dockerfile relay` → exit 0 (clippy without warnings, all tests).

**Line cap** — `signal.rs` ≤ 250, `session.rs` ≤ 350, `registry.rs` ≤ 400. **Context Sync** — `relay/CONTEXT.md`: files and invariants (an entry belongs to its connection).

## Slice 4 — Relay: mode `edge`, port range, flows

Contracts: R18 (mode `edge`).

**Files and symbols** — `relay/src/edge.rs` (create: `run_edge`, `EdgeIn`, `EdgeOut`), `relay/src/ports.rs` (create: `PortRange`), `relay/src/config.rs` (`Mode::Edge`, `relay_port_min`, `relay_port_max`), `relay/src/turn.rs`, `relay/src/turn_handlers.rs`, `relay/src/main.rs`, `relay/src/lib.rs`, `relay/tests/edge.rs` (create).

**Edit instructions**

1. `Config`: `relay_port_min`, `relay_port_max` from `RELAY_PORT_MIN`, `RELAY_PORT_MAX`; both or neither, 1024 ≤ min ≤ max, else the error `RELAY_PORT_MIN and RELAY_PORT_MAX must both be set`. `PortRange::bind(&self) -> io::Result<UdpSocket>` tries the ports from a random start, each once; without a range it binds `0.0.0.0:0`. `handle_allocate` uses it; no free port gives 508 "Insufficient Capacity".
2. `Config` gets `session_secret: String` (32 random bytes in hex, made in `from_env`). `handle_*` in `turn_handlers.rs` accept credentials of `turn_secret` **or** `session_secret`: `check_auth` and `verify_or_challenge` take `secrets: &[&str]` and use the first that verifies. TURN is refused with 403 only when `turn_secret` is unset **and** the mode is `all` or `signal` without a registration; mode `relay` and `edge` always have the session secret.
3. `Allocation` gets `id: u64` (counting from 1), `user: String` (the part of the TURN user name after `:`; only `0-9a-f`, at most 16, else empty), `last_peer: Mutex<Option<SocketAddr>>`, `bytes_in`, `bytes_out`, `last_used: AtomicU64`, `created: Instant`. They are raised where `metrics.record_relay_in/out` is called. `pub async fn flows(allocs: &AllocMap, max: usize) -> Vec<Flow>` with the fields of R18, the most recently used first.
4. `run_turn_server` gets `hooks: Arc<TurnHooks>`; `TurnHooks` holds `expected: Mutex<HashMap<[u8;12], Instant>>` (at most 16, 20 s) and `seen: mpsc::Sender<[u8;12]>`. `dispatch_stun` reports a binding request whose `txn` is expected, and answers it as any other.
5. `edge.rs`: reads lines of at most 4096 bytes from standard input. The first must be `start` with `ip` public (or loopback when `EDGE_TEST=1`) and `min` ≤ `max`; anything else ends with exit code 2 and one line `{"t":"failed","why":"start"}`. Then it follows R18. Log lines go to standard error without addresses. No HTTP, no master, no name lookup.
6. Tests in `edge.rs` run the built program (`env!("CARGO_BIN_EXE_lightsout-relay")`): `ready`; `expect` then a binding request gives `seen`; `open` gives two ports of the range and both answer; an allocation with credentials from `secret` gets a port of the range and appears in `stats` with its `user` and rising bytes; a wrong secret gets 401; closing the input ends it with 0 within 2 s.

**Do not touch** — `registry.rs`, `signal.rs`, `session.rs`.

**Verification**: `docker build --target test -f relay/Dockerfile relay` → exit 0.

**Line cap** — `turn_handlers.rs` has 484 lines: first move `check_auth`, `verify_or_challenge`, `send_signed_err`, `send_nonce_err` into a new `relay/src/turn_auth.rs`. **Context Sync** — `relay/CONTEXT.md`: mode `edge`.

## Slice 5 — Relay: challenges, eviction, tests for clients

Contracts: R17, R16 (`turn`).

**Files and symbols** — `relay/src/probe.rs` (create: `binding`, `relay_round_trip`), `relay/src/scores.rs` (create: `ScoreBoard`, `Class`), `relay/src/challenge.rs` (create: `run_challenges`, `on_challenge_ok`), `relay/src/checks.rs` (create: `selftest`, `speed`, `mint_turn`), `relay/src/{session,signal,signal_msg,registry,config,lib,main}.rs` (edit), `relay/tests/{integration,directory}.rs` (edit: mark registered nodes listed via `set_listed` where tests expect discoverability without running live challenges), `relay/tests/challenge.rs` (create).

**Edit instructions**

1. `probe.rs`, on `stun_wire.rs`: `binding(to: SocketAddr, txn: [u8;12], tries: u8) -> Option<SocketAddr>` (the mapped address; only an answer from `to` with this `txn` counts); `relay_round_trip(to, username, credential) -> Result<(), &'static str>` as in R17, errors `allocate`, `address` (the relayed address has another IP than `to`), `permission`, `data`; 3 s in all.
2. `scores.rs`, pure, with the time as a parameter: `push(node_id, ip, class, pass, now) -> Verdict` where `Verdict` is `Keep(u8)`, `List(u8)` or `Evict { retry_after: u64 }`; `may_register(node_id, ip, class, now) -> Result<(), u64>`. Rules and numbers of R17.
3. `challenge.rs`: one task that wakes every second and starts due challenges, at most 16 at a time. It sends `challenge` first and the binding request 500 ms later. The answer of the node is matched by `id` and connection. After each: `ScoreBoard::push`, then `registry.set_listed`; on `Evict` `evicted` to the node, the class off, and a log line `node evicted: <node_id> <class> <reason>` without the address. Remove the interim line of Slice 3. `CHALLENGE_SECS` (default 60, 10 to 600) in `config.rs`.
4. `session.rs`, `register`: `may_register` for each class; a class that is locked out is left out, and when none is left the answer is `{"type":"evicted", …}` with the rest of the time.
5. `checks.rs`: `selftest`, `speed` and `turn` with the limits of R17 and R16 for each connection; `selftest` refuses private addresses and endpoints of different IPs with `invalid`. `mint_turn` uses `compute_turn_rest_password`.
6. Tests: a node that answers both ways is listed after one pass; one whose endpoint is a foreign STUN server is never listed; one that stops answering is out after 3 challenges and is refused a new registration for 600 s (clock of `ScoreBoard`), then 1200; 5 of 10 passes evict; a node with a wrong block loses `cache_node` but keeps `turn`; `turn` credentials work on a real `run_turn_server`; the 11th `turn` in a minute is refused.

**Do not touch** — `turn*.rs`, `edge.rs`, `admin*`.

**Verification**: `docker build --target test -f relay/Dockerfile relay` → exit 0. The tests use `CHALLENGE_SECS` 10 or call the functions directly; the file runs in under 90 s.

**Line cap** — each new file ≤ 350. **Context Sync** — `relay/CONTEXT.md`.

## Slice 6 — Relay: sealed jobs through the master

Contracts: R19, R7 (`D`).

**Files and symbols** — `relay/src/jobs.rs` (create: `JobIndex`, pure), `relay/src/job_route.rs` (create: what comes over a connection), `relay/src/{session,signal,signal_msg,registry,lib}.rs` (edit), `relay/tests/jobs.rs` (create). Note: `Outbox` exposes `tx` (or `raw_tx()`) so `checks.rs` and do-not-touch `challenge.rs` keep their existing `&mpsc::UnboundedSender<String>` signatures; `signal.rs` initializes `Outbox` and decrements `queued` in the writer task; `registry.rs` adds a public getter for best-score holder lookup.

**Edit instructions**

1. `jobs.rs`, without sockets, time as a parameter: `JobIndex` with `jobs: HashMap<String, Job>` (`to`, `till`, `size`, `giver`, `holders: Vec<String>` ≤ 3), `of_device`, `of_giver` (bytes and count) and `done` (`HashMap<String, DoneEntry>`, 48 h, 10 000, oldest out). Functions: `check_put(giver, job, to, till, size, nodes, now) -> Result<(), &'static str>` with the words of R19; `add_holder(job, node) -> bool`; `holding(node, list) -> Vec<String>` (what to drop); `list_for(device, now)`; `holders_for(job, device)`; `finish(done) -> Option<Finished { holders, giver }>`; `node_gone(node)`; `expire(now)`. At most 200 000 jobs in the index, then `busy`.
2. `Session.tx` becomes `Outbox { tx: mpsc::UnboundedSender<String>, queued: Arc<AtomicUsize> }`; the writer task lowers `queued` after each frame. `Outbox::room(&self, n) -> bool` is false above 4 MiB. Every present `send_json` goes through it.
3. `job_route.rs`: a put is one state for each connection (`nodes`, `next_n`, `got`, `size`), ends after 60 s without a part, and passes each part on without decoding more than its length. Wrong order, a longer total or a part over 32 768 bytes ends it with `invalid`, and the nodes get `{"type":"store_end","job","bad":true}`, on which they delete what they have.
4. Takes: `req` from a counter; the answers of the node are passed on in order; a holder that says `gone`, ends, or is silent for 10 s is left and the next is asked from `n` 0; the client restarts at `n` 0. No holder left: `{"type":"job_data","job","gone":true}`.
5. `job_done`: `verify_done`, then R19. The state of an unknown job is kept without a giver.
6. Tests: kept by 3, a fourth refused, also by a second give; 5 MiB + 1 byte of one giver is `limit`; `till` of 48 h + 120 s is `till`; a device that is not in `to` gets nothing; a forged `done` and one of a device outside `to` change nothing; the right one drops all three and tells a giver who connects later; a holder that goes away in the middle of a take is replaced; `holding` after a restart of the master rebuilds the index and drops a fourth copy.

**Do not touch** — `turn*.rs`, `edge.rs`, `challenge.rs`.

**Verification**: `docker build --target test -f relay/Dockerfile relay` → exit 0. **Line cap** — `jobs.rs` ≤ 400, `job_route.rs` ≤ 400. **Context Sync** — `relay/CONTEXT.md`: the master never keeps bytes unless it is a node.

## Slice 7 — Relay: caching server nodes, version 0.2.0

Contracts: R17, R19.

**Files and symbols** — `relay/src/cache.rs` (create: `CacheStore`), `relay/src/cache_node.rs` (create: `CacheNode::handle`), `relay/src/relay_client.rs`, `relay/src/main.rs`, `relay/src/config.rs`, `relay/src/admin.rs`, `relay/src/admin_ui.html`, `relay/Cargo.toml`, `relay/Dockerfile`, `relay/README.md` (edit), `relay/tests/cache.rs` (create).

**Edit instructions**

1. `config.rs`: `CACHE_DIR` (unset: no caching) and `CACHE_LIMIT_MB` (default 200, 50 to 10 000).
2. `CacheStore::open(dir, limit)`: files `jobs/<job>` (one JSON line, then the bytes; written as `.new`, synced, renamed; 0600), as in R7. The job id is checked as 64 lower-case hex before it is a file name. Limits: 1 200 000 bytes a job, 5 MiB and 200 jobs a giver, 48 h, the total limit; full → `full` (no job gives way). Damaged and expired files go away at the start and every 60 s. An unwritable folder ends the program with exit code 2 and `CACHE_DIR is not writable`.
3. `CacheNode::handle(msg) -> Vec<Value>` answers `store*`, `fetch` (parts of 32 768 bytes), `drop`, `probe` and the cache part of `challenge` (one block at a time, in memory). `relay_client.rs` uses it, sends `holding` after `registered`, sends the new `register` with `session_secret` as `turn_secret` only when `SIGNAL_URL` begins with `wss://` (else without the capability `turn`, with one warning), answers `challenge` with the `TurnHooks` of Slice 4, and on `evicted` waits `retry_after` before the next connection. In `MODE=all` with `CACHE_DIR` the same `CacheNode` is attached to the registry in the process, as a node with the server's own id; it and the own relay are listed without a challenge.
4. `/admin`: `/admin/api/stats` also gives `cache: {enabled, jobs, bytes, limit}` and `index_jobs`; `/admin/api/nodes` gives `reliability`, `listed` and `capabilities`. In `admin_ui.html` two tiles "Cached jobs" and "Cache used", and the columns "Capabilities" and "Reliability" in the table of nodes, with the classes of the present tiles and cells.
5. Version 0.2.0 in `Cargo.toml` and the image label. The Dockerfile takes the target from `rustc -vV` instead of the fixed `x86_64-unknown-linux-musl`, so that it builds on arm64; it creates `/data` owned by `10001:10001`; a new last-but-one stage `FROM scratch AS bin` holds only `/lightsout-relay`. `runtime` stays the last stage.
6. `README.md`: the new variables (`MASTER_ID`, `OPEN_NODES`, `TRUST_PROXY`, `CHALLENGE_SECS`, `CACHE_DIR`, `CACHE_LIMIT_MB`, `RELAY_PORT_MIN`, `RELAY_PORT_MAX`), an example of a public master with `OPEN_NODES=1`, `TRUST_PROXY=1` and `-v lightsout-cache:/data -e CACHE_DIR=/data`, what operators see, and how a master gets into `masters.json`. Tests: limits, restart, `../` as a job id, a stored job that is fetched whole by hash, `MODE=relay` against a master in one process.

**UI** — Sibling: the present tiles and table of `admin_ui.html`. No new colour.

**Do not touch** — `jobs.rs`, `scores.rs`.

**Verification**

```bash
docker build --target test -f relay/Dockerfile relay
docker build -t fayalrafa/lightsout-relay:0.2.0 -f relay/Dockerfile relay
docker images fayalrafa/lightsout-relay:0.2.0 --format '{{.Size}}'
```

Pass when: exit 0 and a size under 8 MB. The image is **not** pushed. **Line cap** — `admin_ui.html` ≤ 450. **Context Sync** — `relay/CONTEXT.md` (≤ 80 lines), `relay/README.md`.

## Slice 8 — Relay program in the Linux packages

**Files and symbols** — `scripts/build-relay-bin.sh` (create), `scripts/build-local-deb.sh`, `scripts/CONTEXT.md`, `linux/packaging/deb/build-deb.sh`, `.github/workflows/ci.yml`, `.github/workflows/release.yml` (edit).

**Edit instructions**

1. `scripts/build-relay-bin.sh [--out DIR]` (default `dist/relay`): `docker build --target bin --output "type=local,dest=<DIR>" -f relay/Dockerfile relay`, then checks that `<DIR>/lightsout-relay` is there and that `file` says "statically linked"; it prints the path. Without Docker: exit 1 and `Docker is needed to build lightsout-relay.`
2. `build-deb.sh`: a new option `--relay-bin PATH`. With it the program goes to `/usr/lib/${PKG_NAME}/lightsout-relay` (0755), so `/usr/lib/ghostdesk/` or `/usr/lib/ghostdesk-headless/`: the two packages have no file in common. The `copyright` text gets a paragraph for `usr/lib/${PKG_NAME}/lightsout-relay` (the here-document is quoted: write this paragraph with a second, unquoted one that appends): `2026 Faycal Rafa and the authors of the Rust crates in relay/Cargo.toml`, licence `AGPL-3.0-only and MIT and Apache-2.0 and ISC`.
3. `build-local-deb.sh`: builds the program when `docker info` works and passes `--relay-bin`; else prints `==> Docker is not running: the packages come without the relay program`.
4. `ci.yml`, job `linux-ubuntu`: before the packages a step "Build the relay program and run its tests": `docker build --target test -f relay/Dockerfile relay` and the script. After the packages a check that `dpkg-deb -c` of both lists a file that ends in `/lightsout-relay`.
5. `release.yml`, job `linux-deb`: the same script on both processors before "Build Full & Headless .deb packages", `--relay-bin` in both calls, and in the OTA folder `install -Dm755 dist/relay/lightsout-relay "${OTA_STAGE}/lightsout-relay"` with `lightsout-relay` added to the names given to `tar`. `rm -rf dist/relay` before the artifacts are uploaded.

**Do not touch** — `install.sh`, `linux/src/host/tr_ota.c` (it unpacks the whole archive).

**Verification**

```bash
bash scripts/build-relay-bin.sh --out dist/relay
bash linux/packaging/deb/build-deb.sh --binary linux/build-headless/ghostdesk-cli --version 3.3.0 --variant headless --relay-bin dist/relay/lightsout-relay --out-dir dist
dpkg-deb -c dist/ghostdesk-headless_3.3.0_amd64.deb | grep -c 'usr/lib/ghostdesk-headless/lightsout-relay$'
```

(first build `linux/build-headless` with the command of `icm/_rules/11-stack-adapters.md`). Pass when: the last line prints `1`. **Context Sync** — `scripts/CONTEXT.md`.

## Slice 9 — Shared: distance probes and ranking

Contracts: R16 (distance).

**Files and symbols** — `shared/reach/lo_rank.c` (create), `shared/reach/lo_reach.h` (new part "distance"), `shared/CMakeLists.txt` (`lo_rank` in the list), `linux/tests/test_reach_rank.c` (create), `linux/CMakeLists.txt` (`test_reach_rank` in the `foreach` of `test_reach_dht`), `shared/CONTEXT.md`.

**Edit instructions**

1. In `lo_reach.h`:

```c
/* ---- distance to relays and caching nodes (R16); no sockets ---- */
#define LO_RANK_MAX 8
#define LO_RANK_TRIES 3
#define LO_RANK_WAIT_MS 1500
typedef struct {
  char id[33];
  lo_addr_t addr;   /* port 0: asked through the master, by number */
  uint32_t load;
  int64_t sent[LO_RANK_TRIES]; /* 0: not yet */
  int32_t rtt[LO_RANK_TRIES];  /* -1: none */
  uint8_t tid[LO_RANK_TRIES][12];
  int32_t median;              /* -1: no answer */
} lo_rank_t;
size_t lo_rank_request(lo_rank_t *r, int which, const uint8_t rnd[12], int64_t now_ms, uint8_t out[20]);
bool lo_rank_answer(lo_rank_t *list, size_t count, const uint8_t *data, size_t len, const lo_addr_t *from, int64_t now_ms);
bool lo_rank_number(lo_rank_t *r, int which, int64_t now_ms);
bool lo_rank_over(const lo_rank_t *list, size_t count, int64_t now_ms);
void lo_rank_sort(lo_rank_t *list, size_t count);
```

2. `lo_rank_request` writes a binding request (type `0x0001`, length 0, the magic cookie, `rnd`) and notes the time. `lo_rank_answer` takes only a success answer (`0x0101`) from the address asked, with that id, within 1500 ms, once. `lo_rank_number` does the same for an answer through the master.
3. `lo_rank_sort` first sets `median` for each: of three the middle one, of two the larger, of one itself, of none -1. Then it sorts by insertion: `median` ascending, -1 last; `load` ascending; `id` ascending.
4. Tests: order with equal medians and different loads; one answer of three; an answer from another address, with another id, too late, and twice; `count` 0; an answer cut off at each length from 0 to 19.

**Do not touch** — `lo_stun.c`; Android's CMake file takes the list from `shared/CMakeLists.txt` and needs no change.

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
ctest --test-dir linux/build-full --output-on-failure -R '^test_reach_(rank|find|dht|stream|nostr)$'
```

Pass when: all pass. **Line cap** — `lo_rank.c` ≤ 160, `lo_reach.h` ≤ 360. **Context Sync** — `shared/CONTEXT.md`.

## Slice 10 — Linux: list of masters, three tiers

Contracts: R16 (list, order, fetch).

**Files and symbols** — `linux/src/net/gd_masters.{h,c}`, `linux/src/net/gd_masters_get.c` (create), `linux/src/util/tr_curl.h` (`TR_CURLOPT_CAINFO = 10065`), `linux/CMakeLists.txt`, `linux/tests/test_masters.c` (create), `linux/tests/fixtures`: none (texts are in the test).

**Edit instructions**

1. `gd_masters.h`:

```c
#define GD_MASTERS_MAX 32
#define GD_MASTERS_FILE_MAX 8000
typedef struct { char id[33], signal_url[256], api_url[256], region[33]; double lat, lon; bool placed; int tier; } gd_master_t;
typedef struct { gd_master_t m[GD_MASTERS_MAX]; size_t count; } gd_masters_t;
size_t gd_masters_parse(const char *json, size_t len, int tier, gd_masters_t *out); /* appends what is valid and new */
void gd_masters_load(gd_masters_t *out);   /* compiled, then the cache file */
bool gd_masters_keep(const char *json, size_t len); /* writes the cache, only a file with version 1 */
```

2. `gd_masters_parse` follows R16 entry by entry; `signal_url` is checked with `gd_net_relay_url()`, `api_url` by a function of its own with the same host rules and without a path. An entry is new when neither its `id` nor its `signal_url` is there. Text over 8000 bytes gives 0.
3. `gd_masters_load`: tier 1 from `GD_MASTERS_BUILTIN`; tier 2 from `relay-masters.json` through `gd_net_file()`. In a build with `GHOSTDESK_TEST_HOOKS` or `TR_NEARBY_TEST_HOOKS` the variable `GHOSTDESK_TEST_MASTERS` (path of a JSON file) replaces the compiled list, and without it the list is empty.
4. `gd_masters_get.c`: `gd_get_t *gd_get_start(const char *url)`, `int gd_get_done(gd_get_t *, char out[GD_MASTERS_FILE_MAX + 1], size_t *len)` (0 running, 200, or -1), `void gd_get_drop(gd_get_t *)`: a detached thread with two references as `gd_net_name_t`, over `tr_curl_get()`: HTTPS only (`TR_CURLOPT_PROTOCOLS`), no redirects, 4000 ms in all, `TR_CURLOPT_NOSIGNAL`, a body over 8000 bytes fails. In the test builds of step 3 `SSL_CERT_FILE` is given as `TR_CURLOPT_CAINFO`. Without libcurl it is -1 at once.
5. `test_masters`: the example of R16 parses; `http://`, `ws://`, a user in the address, a query, a bad region, `lat` 91, version 2, broken JSON, 40 entries (32 stay) and 8001 bytes; the order compiled then cached; a cached entry with the same id or the same address is dropped; `gd_masters_keep` refuses a broken text and leaves the old file; `gd_get_start("http://127.0.0.1/")` gives -1 without a connection (a listening socket sees none).

**Do not touch** — `gd_net*.c`, `tr_curl.c`.

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
ctest --test-dir linux/build-full --output-on-failure -R '^test_masters$'
```

Pass when: it passes. **Line cap** — each ≤ 250. **Context Sync** — none (Slice 11 writes `linux/CONTEXT.md` for both).

## Slice 11 — Linux: directory client, state, CLI

Contracts: R16.

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `linux/src/net/gd_dir.h` | create | public part and `#ifdef GD_DIR_INTERNAL` with `struct gd_dir` |
| `linux/src/net/gd_dir.c` | create | the thread, choice of the master, handshake, failover |
| `linux/src/net/gd_dir_list.c` | create | `directory`, distance, sorted lists, place hint |
| `linux/src/net/gd_dir_page.c` | create | `gd_dir_state` |
| `linux/src/net/gd_net.h`, `linux/src/net/gd_net_page.c` | edit | field `gd_dir_t *dir`; `gd_net_dir()`, `gd_net_outside()`; create, free, state |
| `linux/src/cli_net.c` | edit | `print_status` |
| `linux/CMakeLists.txt`, `linux/tests/test_dir.c`, `linux/tests/test_net.c` | edit / create / edit | |
| `linux/CONTEXT.md` | edit | one paragraph |

**Edit instructions**

1. `gd_dir_t *gd_dir_new(gd_net_t *net, tr_nearby_t *n, void (*changed)(void *), void *user)` starts one thread through `tr_nearby_spawn`; `gd_dir_free` after the engine stopped. The thread polls its wake descriptor, `engine->stop_fd`, the WebSocket (`gd_net_ws_*`, URL `signal_url`) and an own UDP socket, at most 200 ms. While `gd_net_on(net)` is false it closes everything and sends nothing. It holds no lock while it calls `changed` or a hook.
2. Choice as R16: states `off`, `looking`, `ready`, `none`. For each master in order: `gd_get_start(api_url + "/healthz")`, then `gd_net_ws_new`; a 5 s limit for the handshake. The proof uses the private key in `n->identity` with the text of R16 and the id **of the list**. After a whole round without a master: `none`, the fetch of tier 2 (at most every 10 min), a new round after 30 s, doubling to 10 min; a change of network (`gd_dir_network_changed()`, called from `addresses()` in `gd_net.c` where the WebSockets connect anew) starts a round at once.
3. `gd_dir_list.c`: `directory` after `welcome`, every 60 s and after a change of network. Then the distance with `lo_rank_*`: relays over the UDP socket, caching nodes with `probe`, the three tries 100 ms apart. Before the first result the old list stays. This computer's own node id is left out. The place hint of R16: the zone name from `/etc/timezone`, else from the target of `/etc/localtime`; the coordinates (`±DDMM±DDDMM` or `±DDMMSS±DDDMMSS`) from `zone1970.tab`, rounded to degrees.
4. `const gd_dir_node_t` (`id`, `endpoint`, `region`, `caps`, `load`, `score`, `rtt`); `size_t gd_dir_relays(gd_dir_t *, gd_dir_node_t out[8])` and `gd_dir_caches(…)` give those with an answer only. `bool gd_dir_send(gd_dir_t *, const char *json, size_t len)` and `gd_dir_listen(gd_dir_t *, gd_dir_msg_fn fn, void *user)` (at most 4 listeners; every message that this file does not take itself goes to them, on the thread, without a lock) are what Slices 13 to 16 use.
5. State, inside `services.net`: `"directory":{"state","source":{"id","url","region"}|null,"masters":[{"id","region","tier","up"}],"relays":[N],"caches":[N],"at":ms}` with `N` = `{"id","endpoint","region","caps":[…],"rtt":int|null,"load","score"}`, nodes without an answer last. `changed` only when the source, the members or the order changed, or a distance by 10 ms or more. CLI, after the present lines of `ghostdesk internet status`:

```text
Master: master-eu-1 (eu-west)
Relays, closest first:
  203.0.113.7:3478  eu-west  12 ms
Message nodes, closest first:
  lo-1a2b3c  eu-west  18 ms
```

   without one `Master: none online`; without nodes `Relays: none`, `Message nodes: none`; a node without an answer ends in `no answer`.
6. `test_dir` (engine as in `test_net`, `TR_NEARBY_TEST_HOOKS`): `gd_dir_test_feed()` gives messages and `gd_dir_test_sent()` takes what was sent instead of the socket. Cases: the signature of `prove` is right for the id of the list although `nonce` names another; a `directory` with 9 relays, a broken endpoint and a member of the wrong type; the sort by fed answers; the state JSON; the source ends and the second master is asked. In `test_net` add: with the switch off, and without an account, no connection comes to a listening "master" named by `GHOSTDESK_TEST_MASTERS`.

**Do not touch** — `gd_net_people.c`, `gd_net_send.c`, the Nostr relays, `linux/src/services/`.

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
ctest --test-dir linux/build-full --output-on-failure -R '^test_(dir|net|masters|invite)$'
```

Pass when: all pass. **Line cap** — `gd_dir.c` ≤ 420, `gd_dir_list.c` ≤ 350, `gd_net_page.c` ≤ 330. Layer: `net/` imports `nearby/`, `shared/`, `util/`, never `services/`. **Context Sync** — `linux/CONTEXT.md` (`src/net/`: masters and directory; ≤ 80 lines).

## Slice 12 — Linux: 48 hours, 5 MiB, three nodes

Contracts: R7 as changed in Slice 2.

**Files and symbols** — `linux/src/services/gd_node.h` (`GD_NODE_KEEP_S`, new `GD_NODE_GIVER_MAX`), `gd_node.c` (`gd_node_give`), `gd_node_store.c` (`load_job`, `gd_node_store_put`), `gd_node_take.c` (`gd_node_take_have`, `gd_node_take_get`), `gd_node_peers.c` (`send_have`, `gd_node_assign_gives`), `gd_node_tick.c` (`needed`), `gd_chat_mail.c` (`KEEP_S`, `run`), `linux/tests/test_node.c`, `linux/tests/test_mail.c`.

**Edit instructions**

1. `GD_NODE_KEEP_S` = `48 * 3600`; `GD_NODE_GIVER_MAX` = `5u * 1024 * 1024`. `gd_chat_mail.c`: `KEEP_S` = `GD_NODE_KEEP_S`, and `till` = the first give of this message + `KEEP_S` (`watched_t` gets `till_s`, set once), so that a later try does not lengthen it. Once `till_s` has passed the message is not given any more and goes only directly.
2. `load_job`: `till` is at most `at / 1000 + GD_NODE_KEEP_S`.
3. `gd_node_store_put`: for every relation `of_giver + size > GD_NODE_GIVER_MAX` → `GD_NODE_LIMIT`; the number stays 20 for strangers and becomes 200 for friends **and** own devices.
4. No copies between nodes: `gd_node_take_have` keeps the part about `done` and the answer for jobs that are done here, and no longer sends `get`; `gd_node_take_get` returns at once; `node_link_t.want`, `want_count`, `want_cap` and their loop in `gd_node_pump_locked` go away. `send_have` still names the jobs, since a node that knows them as done answers.
5. `gd_node_give` on a computer that is a node: the job is stored here and also becomes a give whose `asked[0]` is this device and `sent[0]` true, so that at most two others get it. `needed()`: a node is also opened for a give when `n->on`.
6. `run()` in `gd_chat_mail.c`: a message with `held` is not given again (`AGAIN_MS` stays for messages that no node kept). Tests: `test_passing_on` (its first comment too: B and C get it as gives) with a fourth node D that gets none; `test_store`: 5 MiB of an own giver, then one byte more is `GD_NODE_LIMIT`; a file with `till` in 7 days is loaded with 48 h; a raw `get` is answered with nothing; `test_through_a_node` passes as it is.

**Do not touch** — the wire format, `gd_node_done.c`, Android (its 7 days are cut to 48 hours here).

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -R '^test_(node|mail|chat|sync|reach)$'
```

Pass when: all pass. **Context Sync** — none (Slice 20 does the catalog).

## Slice 13 — Linux: messages through a master

Contracts: R19, R8.

**Files and symbols** — `linux/src/net/gd_dir_jobs.{h,c}` (create), `linux/src/net/gd_dir.{h,c}` (edit: `struct gd_dir.jobs`, `gd_dir_jobs_tick` on `dir_main`, `gd_dir_jobs_reset` on `drop_conn`/switch-off, `gd_dir_jobs_free` in `gd_dir_free`), `linux/src/net/gd_net_ws.c` and `gd_net.h` (`size_t gd_net_ws_room(const gd_net_ws_t *)`: free bytes of the out buffer), `linux/src/services/gd_chat_mail.c` → its receiving half moves to `linux/src/services/gd_chat_mail_in.c` (create: `blocked`, `take_media`, `writer_of`, `take`, `receive`, `on_receive`, `on_net_mail`, `on_net_done`), `linux/src/services/gd_chat_mail_internal.h` (create), `linux/CMakeLists.txt`, `linux/tests/test_dir_jobs.c` (create), `linux/tests/test_mail.c` (one case), `linux/CONTEXT.md`.

**Edit instructions**

1. Split `gd_chat_mail.c` first (445 lines), without a change of behaviour: `mail_t`, `watched_t` and the shared functions are declared in the internal header. `test_mail` must pass before going on.
2. `gd_dir_jobs.h`: `bool gd_dir_give(gd_dir_t *, const char *job, const char (*to)[TR_NEARBY_ID_LEN + 1], size_t count, int64_t till_s, const uint8_t *data, size_t len)` (copies the data; false when no caching node with an answer is known or 8 wait already) and `void gd_dir_jobs_hooks(gd_dir_t *, gd_net_mail_fn mail, void (*kept)(void *user, const char *job), gd_net_done_fn done, void *user)`.
3. Giving: one job at a time; `nodes` = the first 3 of `gd_dir_caches()`; after `job_go` a part goes out whenever `gd_net_ws_room()` is over 64 KiB. No `job_go` in 10 s, or no `job_kept` 60 s after `job_end`: it is over, and the chat tries again by its own clock. `job_no` `done`: nothing; the `job_done` comes by itself.
4. Taking: each entry of `jobs` that is not in a list of the last 256 taken is fetched, one at a time; `n` must go up by one from 0; the total is at most `GD_NODE_DATA_MAX`. The whole job goes to the hook `mail` (which gives the `D` object); on true `job_done` is sent, on false the job is left and asked for again at the next connection, at most 3 times.
5. In `run()`: `watched_t` gets `master_ms` and `by_master`. When the message is due for the relays (`RELAY_AFTER_MS`, or `AFTER_MS` without a node in reach) and `gd_net_dir(net)` is `ready`, it is sealed and given with `gd_dir_give`; false: again after 30 s. `kept` sets `held` and `by_master`. The Nostr branch asks `(!msg->held || w->by_master)` instead of `!msg->held`, so that phones still get it. `PER_RUN` holds for both.
6. Tests: `test_dir_jobs` with the fed messages of Slice 11: a give of 100 000 bytes in 4 parts, equal by hash; a wrong `n`; a job that is longer than its `size`; 3 nodes named, never this computer; the switch goes off in the middle of a give. `test_mail`: a message kept by a master is still offered to `gd_net_mail`, and only once.

**Do not touch** — `gd_mail.{h,c}`, `gd_node*.c`, `gd_net_send.c`.

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
ctest --test-dir linux/build-full --output-on-failure -R '^test_(dir|dir_jobs|mail|chat|net|node)$'
```

Pass when: all pass. **Line cap** — `gd_dir_jobs.c` ≤ 400, `gd_chat_mail.c` ≤ 320, `gd_net_ws.c` ≤ 425. **Context Sync** — `linux/CONTEXT.md`: one clause at `src/net/` and one at the chat.

## Slice 14 — Linux: edge child and self-test

Contracts: R18, R17 (check of a client).

**Files and symbols** — `linux/src/util/gd_edge.{h,c}` (create: the child process), `linux/src/services/gd_node_check.{h,c}` (create: the check), `linux/src/services/gd_node_measure.c` (create: disk, memory, metered), `linux/src/services/gd_node_internal.h` (edit if needed for check state fields on `struct gd_node`), `linux/src/net/gd_dir_check.{h,c}` (create: `ping`, `selftest`, `speed` over the directory), `linux/src/net/gd_dir.{h,c}` (edit: `gd_dir_masters_known(const gd_dir_t *)`, notify `gd_dir_check` on `pong`/messages, `gd_dir_check_tick` on `dir_main` to pace `speed_part` frames via `gd_net_ws_room()`, reset/free check state), `linux/CMakeLists.txt`, `linux/tests/{test_edge,test_node_check}.c` (create), `linux/tests/fake-edge.py` (create), `linux/CONTEXT.md`.

**Edit instructions**

1. `gd_edge`: `const char *gd_edge_program(void)`: `GHOSTDESK_RELAY_BIN` in test builds, else `lightsout-relay` beside `/proc/self/exe`, else `/usr/lib/ghostdesk/lightsout-relay`, else `/usr/lib/ghostdesk-headless/lightsout-relay`; NULL without an executable file. `gd_edge_start(const gd_edge_conf_t *, gd_edge_fn, void *user)`: `fork` and `execve` with only `MODE=edge` in the environment, two `O_CLOEXEC` pipes, standard error to `/dev/null`, `PR_SET_PDEATHSIG` `SIGTERM`; the secret goes in the line `start`, never into the arguments or the environment, and is wiped after. One thread reads lines of at most 65 536 bytes and calls `fn` for each object. `gd_edge_say(…)`; `gd_edge_stop()` closes the input, waits 2 s, then `SIGKILL`, and reaps.
2. `gd_node_measure.c`: the items `disk` (file `node/check.tmp`, removed in every case; `posix_fadvise` `DONTNEED` before reading), `memory` (`/proc/meminfo`), `metered` (`nmcli -t -g GENERAL.METERED device show` through `tr_proc_capture`, 3 s; a line that begins with `yes` fails it).
3. `gd_dir_check.c`: the three measurements with the numbers of R17 and R18; answers `-1` when the master does not answer in 20 s.
4. `gd_node_check.c`: `gd_node_check_run(gd_node_t *)` starts one thread; the items in the order of R18, each stored as it ends so that the page can show progress. For `ports` it starts an edge child (or uses the running one) with the outside address of `gd_net_outside()`, asks it to `open` two, and sends `selftest` with the three endpoints. The result is written to `node/check.json` by `tr_settings_write_atomic_0600`: `{"at":ms,"ip":str,"wan":bool,"tier","items":[…]}`. A damaged file counts as no check.
5. The tier is a pure function: `gd_check_tier_t gd_node_check_tier(const gd_check_item_t *items, size_t count, bool masters_known, double mbit)`.
6. Tests: `test_node_check`: a table of 12 cases for the tier (each single item failing, uplink 0.9, 1, 7.9 and 8, no master known), the file read back, a damaged one. `test_edge` with `fake-edge.py` (the protocol of R18 in 60 lines): start, `ready`, `seen`, `stats`, a program that hangs is killed within 3 s, one that dies calls `fn` with `{"t":"ended"}`, and `/proc/<pid>/environ` and `cmdline` hold no secret.

**Do not touch** — `gd_node_page.c`, `gd_node_tick.c` (Slice 15).

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
ctest --test-dir linux/build-full --output-on-failure -R '^test_(edge|node_check|dir|proc)$'
```

Pass when: all pass. **Line cap** — each ≤ 350. Layer: `util/gd_edge.c` uses only `tr_json`. **Context Sync** — `linux/CONTEXT.md`: `gd_edge`, `node/check.json`.

## Slice 15 — Linux: chores behind the test

Contracts: R17, R18, R19 (to the node).

**Files and symbols** — `linux/src/services/gd_node_wan.c` (create: this computer as a node of a master), `gd_node.h` (`gd_node_set` signature if updated), `gd_node_internal.h`, `gd_node.c` (`gd_node_set`, `load_settings`), `gd_node_page.c` (`gd_node_state`, `gd_node_action`), `gd_node_tick.c`, `gd_node_log.c` (no change of format), `linux/src/cli_node.c`, `linux/tests/test_node.c`, `linux/tests/test_node_wan.c` (create), `linux/tests/test_mail.c` (write passing `check.json` before `node/set` `on:true`, and add stubs for `gd_net_outside`, `gd_dir_masters_known`, `gd_dir_check_*`, `gd_dir_listen`, `gd_dir_send`), `linux/CMakeLists.txt`, `linux/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`.

**Edit instructions**

1. `struct gd_node`: `on` keeps its meaning (messages); new `bool relay`. `node.json`: `{"on","relay","limit"}`; a missing `relay` is false. `gd_node_set(n, on, relay, limit)`.
2. `node/set` takes `{on?, relay?, limit?}`. Turning a chore on without a check, or with one that does not give it, is refused by the host with 409 and: `Check this computer first.`; for `on` `This computer cannot keep messages: <reason>.`; for `relay` `This computer cannot relay: <reason>.` The reason is that of the first failed item: `disk` "not enough free or fast storage", `memory` "not enough free memory", `metered` "the connection is metered", `master` "no steady connection to a master", `uplink` "the upload is too slow", `program` "the relay program is missing", `ports` "the router lets nothing in". Turning off always works. New action `node/check` → `{}`; 409 `A check is running.`; 429 `Wait a minute before the next check.`
3. `gd_node_wan.c`, a listener of the directory: with a chore on and `check.wan` it registers under the device id (`cache_node`; with `relay` also `stun`, `turn`, the endpoint and the secret of the running edge child), sends `heartbeat` every 15 s, and answers `probe`, `challenge` (`expect` to the child 500 ms before the binding request arrives, `seen` from it; the block in memory), `store*` (into `gd_node_store_put` with `rel` = stranger and `giver` = the device of the message; `from` empty), `fetch`, `drop` and, after `registered`, sends `holding`. A stored job for a device in reach is also delivered directly, as any other; its `done` then goes to the master as `job_done`.
4. The edge child runs only while `relay` is on; when it dies it is started again after 5 s, doubling to 5 min; three deaths in 10 min turn the chore off with `unfit`. A new outside address restarts it.
5. The checks by themselves (R18): 7 days, address, `evicted`; and once 60 s after the first start with 3.3 when `node.json` says `on` without a `check.json`: until that check is over the chore stays on. A chore that is not given any more goes off, with the log line `{"ev":"unfit","why":<item id>}`. State: the present fields, and `"chores":{"cache":{"on","allowed"},"relay":{"on","allowed"}},"check":{"state":"none"|"running"|"done","at","tier","wan","items":[…]},"listed":{"relay":bool,"cache":bool,"score":int|null}`.
6. CLI: `ghostdesk node on|off` (messages), `ghostdesk node relay on|off`, `ghostdesk node check` (waits, prints one line for each item `ok  Storage  120 MB/s` or `no  Ports  …`, then `Result: relay and messages` | `messages only` | `not suitable`), and `status` with the lines `Messages: on`, `Relay: off`, `Listed by the master: yes, 98 %`. Tests: turning on without a check is 409; each reason; a check that fails later turns off and logs; a store over 5 MiB from one giver is `store_no` `limit`; a `fetch` of an unknown job is `gone`; the messages of a wrong shape. `test_node` gets a helper that writes a passing `check.json` before `on`.

**Do not touch** — `gd_node_store.c`, `gd_node_take.c`, `gd_dir*.c`.

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
ctest --test-dir linux/build-full --output-on-failure -R '^test_(node|node_wan|node_check|mail|host_hub)$'
```

Pass when: all pass. **Line cap** — `gd_node_wan.c` ≤ 420, `gd_node.c` ≤ 350, `cli_node.c` ≤ 220. **Context Sync** — `linux/CONTEXT.md`; `icm/_rules/11-stack-adapters.md`: the actions `node/{set,clear,log,check}`, the CLI, `node/check.json`, ports UDP `3478` and `49160`–`49223` while relaying.

## Slice 16 — Linux: traffic list, relays for calls

Contracts: R18 (`stats`), R16 (`turn`).

**Files and symbols** — `linux/src/services/gd_node_traffic.c` (create), `gd_node_internal.h`, `gd_node_page.c` (action `traffic`), `gd_node_take.c`, `gd_node_peers.c`, `gd_node_wan.c` (one call each), `linux/src/nearby/tr_reach.h`, `linux/src/nearby/tr_reach_stream.c` (count passed bytes in `turn_passed()` and `tr_reach_data()`, keep ≤ 500 lines), `linux/src/nearby/tr_reach_pass.c` (`tr_reach_passing`), `linux/src/net/gd_dir_turn.{h,c}` (create), `linux/src/net/gd_dir.{h,c}` (edit: `struct gd_dir.turn`, message dispatch, `gd_dir_turn_tick`/`reset`/`free`), `linux/src/services/gd_call_page.c` (the list `ice`), `linux/src/cli_node.c`, `linux/tests/{test_node,test_dir,test_call}.c`, `linux/CMakeLists.txt`, `linux/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`, `icm/_rules/05-security-and-secrets.md`.

**Edit instructions**

1. A ring of 64 rows in memory, `gd_traffic_t`: `id`, `kind` (`relay`, `keep`, `deliver`, `pass`), `peer` (a device id or code), `other` (the receiver, or empty), `via` (`relay`, `lan`, `tailnet`, `bluetooth`, `internet`, `master`), `link` (`ip:port`, or the id of the master), `in`, `out`, `status` (`active`, `waiting`, `delivered`, `refused`, `expired`, `ended`), `since`, `until`. An ended row stays for 60 s; `waiting` rows are the jobs in the store, the newest 32.
2. Sources: jobs coming in, going out, refused and done in `gd_node_take.c`, `gd_node_peers.c` and `gd_node_wan.c` through `gd_node_traffic_job(n, …)`; TURN flows from the last `stats` of the child; passed streams from the new `size_t tr_reach_passing(tr_nearby_t *, tr_reach_pass_t *out, size_t cap)` (`from`, `to`, `bytes`; the counting is added where a passed chunk leaves).
3. `node/traffic` → `{"rows":[{"id","kind","peer":{"name","code"},"other":{"name","code"}|null,"content":"message"|"stream","via","link","in","out","status","since"}],"rate":{"in","out"}}`, `rate` in bytes a second over the last 5 s; active rows first, then the newest. `name` comes only from devices, friends and contacts that this computer knows already, matched by id, for a TURN flow by its first 16 digits; else it is empty and the code stands. With no chore on: `{"rows":[],"rate":{"in":0,"out":0}}`.
4. Nothing of this goes to `node.log`, the standard error, `GET /api/hub/state` or a file. `test_node` reads both logs after a run and finds none of the addresses.
5. `gd_dir_turn.c`: `void gd_dir_turn_want(gd_dir_t *)` asks for credentials of the two closest relays when none are younger than 50 min; `size_t gd_dir_turn(gd_dir_t *, gd_turn_t out[2])` (`urls`, `username`, `credential`). `gd_call_page.c` calls the first when a call starts to ring in or out, and adds to `ice` after the STUN servers `{"urls","username","credential"}` for each. The desktop hands the list to `RTCPeerConnection` as it is. `gd_call_state` stays free of waiting.
6. CLI `ghostdesk node traffic`: a table `KIND PEER VIA LINK IN OUT STATUS`, or `Nothing is being carried.` Tests: rows for a kept, a refused and a delivered job; a flow with a known and an unknown code; `ice` with and without credentials; credentials for a node that was not asked for are ignored.

**Do not touch** — `gd_node_log.c`, `gd_call_serve.c`, Android and the control link (their lists stay).

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
ctest --test-dir linux/build-full --output-on-failure -R '^test_(node|node_wan|dir|call|reach)$'
```

Pass when: all pass. **Line cap** — `gd_node_traffic.c` ≤ 300, `gd_call_page.c` ≤ 420. **Context Sync** — `linux/CONTEXT.md`, `icm/_rules/11-stack-adapters.md` (`node/traffic`), `icm/_rules/05-security-and-secrets.md` §8: "A computer that relays shows its owner, live and only while the page is open, the addresses and device codes of what it carries (`node/traffic`); they are never stored or logged. A master sees the address and device id of everybody who is connected to it, and which device leaves a job for which."

## Slice 17 — Isolated network test `relay-e2e`

**Files and symbols** — `relay/src/config.rs` (read `ALLOW_PRIVATE_NODES=1` into `allow_private_nodes`, default `false`, for isolated test networks using RFC 5737 `203.0.113.0/24`), `relay/README.md` (note `ALLOW_PRIVATE_NODES` is test-only), `.blocks/relay-e2e.py` (create), `.blocks/tls-front.py` (create), `.blocks/INDEX.md` (two lines), `icm/_rules/11-stack-adapters.md` (the command beside `net-e2e`).

**Edit instructions**

1. `tls-front.py --listen IP:PORT --to IP:PORT --cert --key`: accepts TLS and passes the bytes on; it ends with its standard input. It stands for Caddy.
2. `relay-e2e.py --bin PATH --relay PATH [--stories a,b] [--log-dir DIR]` takes `World`, `hub`, `account` and `internet` from `net-e2e.py` as that one takes them from `reach-e2e.py`. On the outer network: two masters (`203.0.113.20`, `203.0.113.21`; `MODE=all`, `OPEN_NODES=1`, `ALLOW_PRIVATE_NODES=1`, `CHALLENGE_SECS=10`, `CACHE_DIR`), each behind `tls-front.py`, three server nodes (`MODE=relay`, `ALLOW_PRIVATE_NODES=1`, with `CACHE_DIR`), and the fakes. `GHOSTDESK_TEST_MASTERS` names a list with both masters. The delays between the nodes are made with `tc netem`: 5, 20 and 60 ms.
3. Stories, each with its own limit of 120 s:
   - `directory`: the state names the first master and three relays in the order 5, 20, 60 ms.
   - `failover`: the first master is stopped; the second is the source within 60 s; the first comes back and is the source again (the 10 min wait is 20 s in test builds: `GHOSTDESK_TEST_FAST=1`).
   - `cache`: alice writes to bob, who is off; the job is on exactly 3 nodes; alice goes; bob starts and has the message once; no node has it any more; alice comes back and sees `delivered`.
   - `limits`: 6 pictures of 1 MiB from alice: the one that passes 5 MiB is refused by every node and stays `waiting`; it arrives when both are there.
   - `check`: a computer behind a router gets `cache`, and `node/set {"relay":true}` answers 409; one with a public address gets `full`.
   - `relay`: carol with a public address relays; a TURN client of the block sends 1 MiB through her; `node/traffic` shows the row with `via` `relay` and its address, and the log files hold no address.
   - `evict`: a server node is cut off with `nft`; it is out of the directory within 60 s, and a registration afterwards is refused.
   - `off`: with the switch off no packet reaches either master.
4. It prints one JSON object `{"ok":true,"stories":{…seconds}}`; exit 77 when namespaces are not allowed, as `net-e2e`.

**Do not touch** — `net-e2e.py`, `net-fakes.py`, `reach-e2e.py`; a fault found in the product stops the slice with `fail: deviation`.

**Verification**

```bash
cmake -S linux -B linux/build-hooks -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF -DGHOSTDESK_TEST_HOOKS=ON && cmake --build linux/build-hooks
docker build --target test -f relay/Dockerfile relay
bash scripts/build-relay-bin.sh --out dist/relay
python3 -m py_compile .blocks/tls-front.py .blocks/relay-e2e.py
python3 .blocks/relay-e2e.py --bin linux/build-hooks/ghostdesk-cli --relay dist/relay/lightsout-relay
python3 .blocks/net-e2e.py --bin linux/build-hooks/ghostdesk-cli
```

Pass when: build/relay tests/py_compile exit 0, a local loopback TLS round-trip smoke test of `.blocks/tls-front.py` passes (including clean exit on stdin close), and both `relay-e2e.py` and `net-e2e.py` print `"ok": true` OR exit `77` when unprivileged user namespaces are blocked by the host kernel/AppArmor. **Line cap** — `relay-e2e.py` ≤ 400. **Context Sync** — `.blocks/INDEX.md`, `icm/_rules/11-stack-adapters.md`.

## Slice 18 — Desktop: relays, chores and the check

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `desktop/src/shared/state.ts` | edit | `NetState.directory?`, `NodeState.{chores,check,listed}?`, new `DirNode`, `CheckItem` |
| `desktop/src/shared/api.ts`, `desktop/src/main/calls.ts` | edit | `nodeSet` with `relay?`, `nodeCheck` |
| `desktop/src/ui/settings/Directory.tsx` | create | the card of masters and nodes |
| `desktop/src/ui/settings/Internet.tsx` | edit | shows it between the state and `Relays` |
| `desktop/src/ui/settings/NodeCheck.tsx` | create | the card of the check |
| `desktop/src/ui/settings/Node.tsx`, `NodeLog.tsx` | edit | two switches, `nodeLine`, `unfit` |
| `desktop/src/ui/words/*.json`, `desktop/test/settings.test.tsx`, `desktop/test/sample-state.json` | edit | |

**Edit instructions**

1. All new fields are optional in the types: an older host does not send them, and then the pages look as in 3.2.
2. `Directory`: `<Card title={t('desk.dirTitle')} note={t('desk.dirNote')}>`. First a `Row icon="node"` with `desk.dirMaster` and the text `<id> · <region>`, or `desk.dirNone`. Then for each relay and caching node, in the order of the host: `Row` with `title` = the endpoint, or the id without one; `text` = region · `desk.dirRelay` and/or `desk.dirCache`; `end` = `{rtt} ms` in `<span className="secret">`; without an answer `dim` and `desk.dirSilent`. At most 8, then a `Button` `desk.nodeShowAll`.
3. `Node`: the card `desk.nodeTitle` holds two `SwitchRow`: `desk.nodeKeep` with `desk.nodeKeepText`, and `desk.nodeRelay` with `desk.nodeRelayText`. `disabled` when `allowed` is false and it is off; then its text is the reason. An older host: the present single switch.
4. `NodeCheck`: `<Card title={t('desk.checkTitle')}>` with a `Row`: title = the result, text = the time (`fullDay`), end = `Button` `desk.checkRun` (`kind="primary"` only while there is no check). While it runs: `<progress className="progress">` with the number of items done of 7, the button disabled. Below, one `Row` for each item: title its name, text the value, `end` `<Icon name="check">` or the word `desk.checkFail`; for `ports` that failed the text is `desk.checkPortsHelp`.
5. Strings (English; the executor writes the same meaning in the other eight languages with `.blocks/i18n-add.py --after desk.nodeText`):
   - `desk.dirTitle` "Relays and message nodes", `desk.dirNote` "Closest first, measured from this computer.", `desk.dirMaster` "Master server", `desk.dirNone` "No master server is online. Direct connections still work.", `desk.dirRelay` "Relay", `desk.dirCache` "Messages", `desk.dirSilent` "No answer"
   - `desk.nodeKeep` "Keep messages for others", `desk.nodeKeepText` "Sealed messages for people who are away, at most 48 hours and 5 MB for each person. This computer cannot read them.", `desk.nodeRelay` "Relay connections for others", `desk.nodeRelayText` "Carries calls between devices that cannot reach each other. It cannot read them. You see their internet addresses, and they see yours."
   - `desk.checkTitle` "What this computer can do", `desk.checkRun` "Check this computer", `desk.checkRunning` "Checking…", `desk.checkNone` "Not checked yet", `desk.checkFull` "Relay and messages", `desk.checkCache` "Messages only", `desk.checkNo` "Not suitable", `desk.checkFail` "Not met", `desk.checkPortsHelp` "Forward UDP ports 3478 and 49160 to 49223 on your router to this computer, then check again."
   - `desk.check.disk` "Storage", `.memory` "Memory", `.metered` "Unmetered connection", `.master` "Connection to the master server", `.uplink` "Upload speed", `.program` "Relay program", `.ports` "Reachable from outside"
   - `desk.nodeWhy.*` for the same seven: "Not enough free or fast storage.", "Not enough free memory.", "The connection is metered.", "No steady connection to a master server.", "The upload is too slow.", "The relay program is missing.", "The router lets nothing in."; `desk.nodeNeedsCheck` "Check this computer first."; `desk.nodeEv.unfit` "Turned off: {why}"
   - `desk.netText` becomes "People who know your username and device code can find this device. They can then learn its internet address. Connections go directly or through relays, which cannot read them. No account is needed."
   - `desk.nodeText` stays for an older host.
6. Tests: both pages with the fields, without them, with no master, with a failed check (the switch is disabled and the reason stands there), and while it runs. `buildCall('nodeSet', [{ relay: true }])` and `buildCall('nodeCheck', [])`; a `relay` that is no boolean is refused. `ANSWERED` does not change.

**UI** — Sibling: `settings/Node.tsx` · Recipe: Settings · Components: `Card`, `Row`, `SwitchRow`, `Button`, `Icon` (`check`, `node`), `.progress`, `.secret`. No new CSS. States: no host, off, no master, empty list, no answer, not checked, running, failed, passed, a region of 32 characters.

**Do not touch** — `parts/`, `theme/`, `Settings.tsx` (the pages exist).

**Verification**

```bash
(cd desktop && bun run types && bun test && bun run build)
python3 .blocks/desktop-shots.py --out dist/shots-relay --sizes 1180x760,420x640
python3 -I icm/_tools/check_ui.py --base main --tokens web/tokens.css 'android/app/src/main/java/com/ghostdesk/android/theme/*.kt' 'android/app/src/main/java/com/ghostdesk/android/ui/ghost/*.kt' web/ghost.js web/ghost.css site/index.html
```

Pass when: exit 0, `"ok": true`, and the pictures of both pages were looked at beside `Settings › Privacy`; their paths stand in `changes.md`. **Line cap** — each `.tsx` ≤ 200. **Context Sync** — `desktop/CONTEXT.md`.

## Slice 19 — Desktop: traffic

**Files and symbols** — `desktop/src/ui/settings/Traffic.tsx` (create: `Traffic`, `trafficWords`), `desktop/src/ui/settings/Node.tsx` (shows it), `desktop/src/shared/{state,api}.ts` (`TrafficRow`, `nodeTraffic`), `desktop/src/main/calls.ts` (`nodeTraffic`, also in `ANSWERED`), `desktop/src/ui/words/*.json`, `desktop/test/settings.test.tsx`.

**Edit instructions**

1. `nodeTraffic: () => { rows: TrafficRow[]; rate: { in: number; out: number } }` → `hub('node/traffic')`, with its answer given to the page. `TrafficRow` has the fields of Slice 16 step 3.
2. `Traffic` asks at once and then every 2 s, only while the page is shown and `document.visibilityState` is `visible`; the timer ends with the component. An answer that fails keeps the last rows and stops the toast: it uses `window.ghostdesk.call` directly, not `act()`.
3. It is shown when a chore is on, right below the switches: `<Card title={t('desk.trafficTitle')} note={t('desk.trafficNote')}>`. First a `Row` with title `desk.trafficNow` (`{down}/s in · {up}/s out`, sizes by `size()`) and, as text, `desk.trafficCount`. Then at most 8 rows: `icon` `call` for `relay`, `chat` for `keep` and `deliver`, `node` for `pass` (all three are in `parts/Icon.tsx`); `title` = the name or code, with ` → ` and the receiver when there is one; `text` = content · way · `link` (the link in `<span className="selectable">`); `end` = the bytes of both ways and the status in `.rowText`. More than 8: `Button` `desk.nodeShowAll` opens a `Sheet` with all, which goes on refreshing. Rows that ended are `dim`.
4. Strings, English, after `desk.nodeOthers`: `desk.trafficTitle` "Traffic now", `desk.trafficNote` "Shown only here and never saved.", `desk.trafficEmpty` "Nothing is being carried.", `desk.trafficNow` "{down}/s in · {up}/s out", `desk.trafficCount` "{count} active", `desk.traffic.message` "Sealed message", `.stream` "Encrypted connection"; `desk.via.relay` "Relay", `.lan` "Local network", `.tailnet` "Tailscale", `.bluetooth` "Bluetooth", `.internet` "Internet", `.master` "Through {link}"; `desk.flow.active` "Active", `.waiting` "Waiting", `.delivered` "Delivered", `.refused` "Refused", `.expired` "Expired", `.ended` "Ended".
5. Tests: `trafficWords` for each kind, way and status; an unknown word is shown as it is; the empty state; 9 rows show 8 and the button; with both chores off there is no card.

**UI** — Sibling: `settings/NodeLog.tsx` · Recipe: Settings, with a Sheet for all · Components: `Card`, `Row`, `Button`, `Sheet`. No chart, no new token, no new CSS. States: empty, one row, many, an ended row, a name of 60 characters, an IPv4 address with a port at 420 px.

**Do not touch** — `NodeLog.tsx`, `parts/`, `theme/`.

**Verification**

```bash
(cd desktop && bun run types && bun test && bun run build)
python3 .blocks/desktop-shots.py --out dist/shots-traffic --sizes 1180x760,420x640
```

Pass when: exit 0 and the pictures were looked at beside the card "Log"; their paths stand in `changes.md`. **Line cap** — `Traffic.tsx` ≤ 150. **Context Sync** — `desktop/CONTEXT.md`, `icm/docs/ui-kit.md` only if a component was added (none is planned).

## Slice 20 — Site, catalog, rules, full checks

**Files and symbols** — `site/index.html` (`#next`, badge of the hero, card `p2p`, card `relay-server`), `site/features.html` (`#relay-server`, the section about the Internet), `icm/docs/features.md`, `icm/docs/features/devices.md` (Node, Over the Internet, Self-Hosted Relay Server, new "Relay Network"), `icm/docs/site-coverage.json`, `icm/docs/history.md`, `README.md`, `AGENTS.md` (row `desktop/`, `relay/`), `CONTEXT.md`.

**Edit instructions**

1. `features.md`: a new row "Relay Network", areas `relay/`, `linux/`, `desktop/`, `shared/`, purpose "Find relays and message nodes through master servers, closest first, and let suitable computers help.", entry points `Settings -> Over the internet`, `Settings -> Node`, `ghostdesk internet status`, `ghostdesk node relay|check|traffic`, status `beta`. Correct in `devices.md`: 48 hours, 5 MiB for each writer, 3 nodes, no copies between nodes; what a master sees; what was tested and what was not (no public master, no two real devices).
2. `site-coverage.json`: `"Relay Network": {"site": "relay-network"}`.
3. `site/index.html`: "No server of ours" in the hero badge becomes "End-to-end encrypted"; in the card `p2p` "no server of ours" becomes "no server that can read you". In `#next` one `<li data-feature="relay-network">`: "Relays that find themselves. Your computer finds the closest relays and message nodes, and can become one after a check." The card `relay-server` also names message caching.
4. `site/features.html`: the variables of 0.2.0 that an operator needs, what operators see, and the ports.
5. `README.md`: in "Over the Internet, without a server of ours" the title becomes "Over the Internet"; add master servers, the check, and `ghostdesk node relay on|off`, `node check`, `node traffic` to the CLI list. `history.md`: one line for 3.3.0 and relay 0.2.0.
6. Run every check of `icm/_rules/11-stack-adapters.md` for Linux, web, desktop and relay.

**Do not touch** — source code; a failing check is a `fail` of this slice.

**Verification**

```bash
node --experimental-default-type=module --test tests/*.test.mjs
ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'
(cd desktop && bun run types && bun test && bun run build)
docker build --target test -f relay/Dockerfile relay
python3 -I icm/_tools/links.py
python3 -I icm/_tools/check_caps.py
python3 -I icm/_tools/check_icm.py
```

Pass when: all exit 0. **Line cap** — `site/index.html` ≤ 500, `AGENTS.md` < 60. **Context Sync** — this slice is it. The archive follows at `04-verify`.

## Final gated step (irreversible — fresh explicit approval required)

Each line is asked for on its own, in this order:

- [ ] **The owner names the first master**: host name with TLS and its region. It runs `lightsout-relay` 0.2.0 with `OPEN_NODES=1`, `TRUST_PROXY=1`, UDP 3478 open. Setting up the server is the owner's work.
- [x] Push the image `fayalrafa/lightsout-relay:0.2.0` and `latest` to Docker Hub.
- [ ] Write the master into `relay/masters.json`, run `.blocks/masters-header.py`, and check `/healthz` and `ghostdesk internet status` against it from this computer.
- [x] Push to `main` and release 3.3.0 (moves `#next` into "What's new"), watch CI, update this computer.

Without a master 3.3.0 can be released too: everything works as in 3.2, and masters can be added later through GitHub (tier 2) without an update.

## Risks

- **Privacy**: a master sees addresses, device ids and who leaves a job for whom; owners of relays see addresses. It is said in the settings, on the site and in rule 05 §8. Contents stay sealed.
- **A bad node** may drop what it keeps. Three copies, the recall test and the way over Nostr and directly make a loss unlikely, not impossible; the writer keeps the message until `done`.
- **Many false devices** could fill nodes, since a device key costs nothing: the total limit, 5 MiB for each writer and the refusal when full bound it. Strangers never displace jobs on a server.
- **Most home computers will get "messages only"**, since a relay needs forwarded ports. That is the intended strictness.
- **Older devices**: hosts of 3.2 still copy jobs between each other; the limit of 3 holds where 3.3 is involved.
- **Rollback**: hosts of 3.2 ignore `relay` in `node.json`, `check.json` and `relay-masters.json`; jobs in the store stay readable.
