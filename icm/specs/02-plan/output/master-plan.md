# Master plan — Find everyone, call anyone

- Run slug: `reach-and-calls` (the archive folder becomes `icm/_archive/runs/YYYY-MM-DD-reach-and-calls/`)
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: approved 2026-12-27 by faycal (auto-proceed)

## Goal

Release 3.1.0: discovery on every network and across two routers, friends as people, QR pairing, calls with camera, screen and control, open and locked channels, the computer as a node, and finding people over the Internet through the BitTorrent DHT and, last, Nostr relays.

## Inputs read

- `icm/specs/01-spec/input/findings.md` (measurements and sources), `icm/docs/nearby-services.md`, `icm/docs/ui-kit.md`, `icm/docs/features.md`
- `icm/_rules/{01,02,07,08,11,15}-*.md`
- `linux/src/nearby/{tr_nearby,tr_nearby_devices,tr_nearby_mesh,tr_nearby_guard,tr_nearby_channel,tr_nearby_service,tr_nearby_receive,tr_nearby_tls,tr_nearby_friends}.c` and headers, `linux/src/mdns/tr_mdns{,_browse}.c`, `linux/src/services/{gd_services.h,gd_walkie*,gd_chat_deliver.c,gd_chat_contacts.h,gd_sync_internal.h,gd_remote_wire.h}`
- Android `nearby/{NearbyDiscovery,NearbyMesh,NearbyAsk,NearbyChannel,NearbyServices,NearbyFriends,NearbyListener,NearbyHub,StreamSocket}.kt`, `walkie/WalkieService.kt`, `remote/{RemoteWire,RemoteAccessibilityService}.kt`, `ui/hub/{HubDevices,DeviceCard,HubScreen}.kt`, `ui/chat/ChatScreen.kt`
- Desktop `src/main/{window,calls,state}.ts`, `src/ui/chat/{Thread,TalkStrip}.tsx`, `src/ui/devices/{deviceModel.ts,DeviceList.tsx}`, `src/ui/settings/{Settings,Privacy}.tsx`, `src/ui/requests/Requests.tsx`, `src/ui/walkie/Lobby.tsx`

## How to read this plan

- `A/` stands for `android/app/src/main/java/com/ghostdesk/android/`, `AT/` for `android/app/src/test/java/com/ghostdesk/android/`.
- Each executor reads: `AGENTS.md`, its slice, **the contracts (R1 to R9) that the slice names**, and the files the slice lists. Nothing else.
- Line caps: 500 for `.c .h .js .py .sh .json .css .html .yml` files. A new file must stay under 450. `.kt`, `.ts` and `.tsx` have no checked cap; keep them under 500 as well.
- Every new `.c` file is added in `linux/CMakeLists.txt` to the main source list and to each test list that the slice names.
- Unless a slice says otherwise: **Rollback** = `git checkout -- <changed files>` and `git clean -f <new files>`; data files of older versions stay readable.
- Every slice ends with `python3 -I icm/_tools/check_caps.py` printing 0 violations, besides its own verification.
- Tests use loopback, `unshare -rn` or fakes. **No test may contact the real DHT, a real relay or a STUN server.** Only Slice 23 step 6 and Slice 27 do, as named there.
- Libraries from outside are fetched only from the address written in Slice 1 or by Gradle; the SHA-256 of each is written to `shared/third_party/README.md`.

## Slice checklist

Executed top to bottom, one fresh subagent or session per slice (`icm/_rules/01-change-pipeline.md` §4).

**Part A — finding devices**
- [x] Slice 1 — Version, contracts document, shared library
- [x] Slice 2 — Linux: search on every interface
- [x] Slice 3 — Android: search on every interface
- [x] Slice 4 — Linux: outer router, `reach` service
- [x] Slice 5 — Android: outer router, `reach` service
- [x] Slice 6 — Isolated network test `reach-e2e`

**Part B — people**
- [x] Slice 7 — Linux: friends are people
- [x] Slice 8 — Android: friends are people
- [x] Slice 9 — Desktop: people in the list
- [x] Slice 10 — Android: people in the list
- [x] Slice 11 — QR codes: host and desktop
- [x] Slice 12 — QR codes: Android scan and show

**Part C — talking**
- [x] Slice 13 — Channels: Linux and desktop
- [x] Slice 14 — Channels: Android
- [x] Slice 15 — Linux: service `call`, signalling
- [x] Slice 16 — Desktop: the call
- [x] Slice 17 — Android: the call
- [x] Slice 18 — Pointing on a shared screen
- [x] Slice 19 — Screen and control in calls

**Part D — node and Internet**
- [x] Slice 20 — Linux: node store and service
- [x] Slice 21 — Messages through nodes, both
- [x] Slice 22 — Desktop: node settings and log
- [x] Slice 23 — Shared: DHT, stream, Nostr events
- [x] Slice 24 — Linux: reached over the Internet
- [x] Slice 25 — Android: reached over the Internet
- [ ] Slice 26 — Add by username, both apps
- [ ] Slice 27 — Docs, site, full checks

---

# Contracts

Slice 1 copies R1 to R9 word for word into `icm/docs/reach.md`. Numbers are big-endian. "Device id", "person", "card", "own", "friend" and the packet frame are those of `icm/docs/nearby-services.md` (C1, C2, C12).

## R1 — Beacon and search

- UDP group `224.0.0.169`, port `7445`, TTL 1, one socket for each IPv4 address of an own Wi-Fi or Ethernet interface, joined and pinned to it (`IP_ADD_MEMBERSHIP`, `IP_MULTICAST_IF`), loopback on, `SO_REUSEADDR` and `SO_REUSEPORT`. An interface that fails is skipped.
- Datagram, JSON, at most 512 bytes: `{"v":1,"t":"here","id":<device id>,"port":<TCP port>}`. No name, no user.
- Sent only while the device is visible (`who` is not `nobody`): a burst after 100, 500 and 2000 ms at the start, after a network change and for each search by hand; then once every 20 s.
- Whoever hears one with another id and a valid port sends the present `hello` (TLS) to the **sender's address** and that port, at most once in 10 s for each address. The beacon itself lists nothing. mDNS stays as it is beside it.
- **Search of the own network**: for each own network, the /24 around the own address, without the own address: TCP connect to port 7445, 500 ms, 50 at a time; each that opens gets a `hello`. It runs 1 s after a start or a network change when that network has shown no device yet, at most once in 10 min for each network, and at every search by hand.

## R2 — The outer network

- **Finding it**: a UDP datagram of 1 byte to `192.0.2.1:33434` (a documentation address that no network uses) with TTL 2, then TTL 3, with `IP_RECVERR`; the address of the router that reports "time exceeded" is read from the error queue, 1 s for each. An answer inside 10/8, 172.16/12 or 192.168/16 that lies in no own network makes its /24 an **outer network**. At most two.
- It is searched like R1, port 7445, once after a network change and at every search by hand.
- An address in an outer network may be **dialled**. Who may connect **to** us does not change: only own networks, loopback and Tailscale.
- Switch `outer` in the settings file, on by default: "Look behind the router".

## R3 — The service `reach`

Carries other connections inside one that is open. `quiet` 0. Judge: with `who` `everyone` all are let in, with `paired` OWN and FRIEND, else `hidden`.

- `args` and `accept` args: `{"v":1,"node":bool,"all":bool}`; `node` says that this side is a node (R7), `all` that its `who` is `everyone` (absent: false; only then is it listed to others).
- **Who opens it**: (a) a device that reached another one in an outer network; (b) every device to each node in reach, at most 4, own ones first, then friends', then others; (c) both ends of an Internet link (R6), by the caller. One for each pair; when both open one, the one opened by the smaller device id stays, the other closes with `ended`.
- `{"t":"list","devices":[{"id","name","user","type","node":bool}]}`, at most 64: who else can be reached through this side: devices with an open `reach` channel here whose `who` is `everyone`, and, from a node, its registry (R7). Sent after opening and at each change, at most once in 2 s. An entry is a claim until a stream to it proved its key.
- **Streams**: `{"t":"open","s":int,"to":device id?,"from":device id?}`; the opener of the channel uses odd numbers, the other side even ones, from 1 and 2 upwards, never twice. Without `to` the stream is for the receiver itself. With `to` the receiver, when it has a `reach` channel to that device, opens a stream there with `from`, and passes everything on; else `shut` with `gone`. Answer `{"t":"ok","s"}` or `{"t":"shut","s","why"}`; `why`: `ended`, `gone`, `limit`, `hidden`.
- Kind `0x80`: `[32-bit s][1 to 65 536 bytes]`, in order. Each side may have 1 MiB unconfirmed in each stream; `{"t":"more","s","n":bytes}` after each 256 KiB that were taken.
- Kind `0x81`: `[32-bit s][1 to 1 400 bytes]`, one datagram, droppable, no window.
- What runs in a stream is the ordinary nearby connection: TLS with both keys, then the first message. The side that opened the stream is the TLS client. So a node that passes on sees neither content nor service.
- Limits: 32 streams in a channel. Passing on: OWN and FRIEND without a limit of speed; others 2 streams and 512 KiB/s, only while the node switch is on. A device that is no node passes nothing on.
- **Route** `reach`: after `lan`, `direct` and `tailnet`, before `bluetooth`. Cards say `Through <name>` when it is passed on, else nothing. It counts as fast (`fast_only` services may use it).

## R4 — Friends are people

- `friend` `args`: `{"op":"ask","v":2,"person":card}`; `accept` args `{"v":2,"person":card,"state":"waiting"|"friends"}`. The host answers **at once**: `friends` when it knows the asker as a friend or had asked the asker itself, else it stores the request and answers `waiting`.
- `{"op":"yes","v":2,"person":card}`: the request was accepted. Let in only when an own device had asked that person, else `invalid`. `{"op":"no","v":2,"person":card}`: refused; the asker forgets its request, nothing is shown. `{"op":"end","person":card?}` as today, for the whole person. `{"op":"card","v":2,"person":card}`: only between friends; both exchange cards (upgrade of entries without one).
- A request without `v` (older version): the present question for 60 s and the present answer. An older host that is asked with `v` 2 asks its owner; an `accept` without `v` means `friends`, without a card.
- Yes, no and end go to every device of the person in reach; what cannot be told now is told when one appears.
- **`nearby-friends.json` / `friends.json`, version 2**: `{"v":2,"friends":[E],"asked":[Q],"asks":[Q]}`; `E` = `{"person":id|"","card":card|null,"id":device id,"name","user","type","since":s,"remote":bool,"ver":int,"dev":device id,"gone":bool}`; `Q` = `{"person":id|"","card":card|null,"id","name","user","type","at":s,"ver","dev","gone"}`. `asked`: who asked us; `asks`: whom we asked. 64 friends, 32 of each request, the oldest gives way; requests end after 30 days. Version 1 is read: each entry gets `person` "" and `card` null.
- **Is a device a friend's?** Yes when an entry that is not `gone` has its `id`, or a card that names it.
- **Joining entries**: when a card arrives for a device of entry X and another entry Y has the same person, or a device named on the card: one entry stays, the older `since`, `remote` true when it was for either.
- **Between own devices** (C11): records `{"r":"f", …E}` and `{"r":"q","of":"asked"|"asks", …Q}`; the larger (`ver`, `dev`) wins whole, the card follows C12.
- A request over a node or the Internet is the same service in a stream.

## R5 — QR codes

- Text: `lightsout://add?v=1&k=<f|d>&id=<device id>&u=<username, percent-encoded>&t=<32 hex>&a=<ip:port, at most 4, comma separated>`. `k` `f`: become friends; `d`: join my account.
- `t` is made at random when the code is shown, is held in memory only, works once and ends after 5 min or when the code is closed.
- The scanner connects to the addresses in turn, then to the device id over any known route, and requires that the TLS key has the scanned `id` (else "This code does not match the device.").
- `f`: `friend` `{"op":"ask","v":2,"person":card,"token":t}` → a right token answers `friends` at once.
- `d`: first message `{"v":1,"type":"join","token":t,"name","device"}` → `{"type":"account","user","secret":hex}` or `refuse` (`invalid`, `limit`). Only when the scanner has no account; the answer is written nowhere but into the account file. The showing side asks nothing further, but a notification names the new device with `Remove`, as today.
- Five wrong tokens within 10 min end every shown code. Tokens are compared in constant time.

## R6 — Over the Internet

- **Find secret**: `F = SHA-256("lightsout-find-v1\n" + U + "\n" + C)`; `U` the username folded as for the account secret, `C` the 16 hex digits of the device code, lower case, no dashes. From it `HMAC-SHA-256(F, label)`: label `sign` = seed of an ed25519 key, `seal` = key for XChaCha20-Poly1305, `nostr` = secp256k1 secret (when it is 0 or not below the order: label `nostr1`, `nostr2` …).
- **Sealed**: `0x01 ‖ 24 random bytes ‖ 16 bytes tag ‖ ciphertext`.
- **Endpoint record**, JSON before sealing: `{"v":1,"id","key":base64 of the 65-byte P-256 point,"at":s,"ep":["ip:port", at most 6],"node":[{"id","ep":[at most 2]}, at most 2],"sig":base64}`. `sig` is by the device key over `lightsout-find-v1\n` + id + `\n` + at + `\n` + ep joined with `,`. A reader drops it when the id is not that of `key`, the signature is wrong, or `at` is more than 3 h old.
- **DHT**: Mainline, BEP 5 and BEP 44, client only (`ro` = 1 in queries). Mutable item, key from `sign`, salt `ep`, value the sealed bytes, at most 1000 bytes as bencoded; `seq` = unix time. Stored on the 8 nearest nodes, again every 45 min and 5 s after the outside address changed. Start: `router.bittorrent.com:6881`, `dht.transmissionbt.com:6881`, `dht.libtorrent.org:25401`, and up to 64 good nodes saved in `dht-nodes`.
- **Outside address**: STUN on the same socket, `stun.cloudflare.com:3478` and `stun.l.google.com:19302`; also the `ip` field of DHT answers.
- **Knock**: "I want to reach you", sealed with the target's `seal`: `{"v":1,"t":"knock","n":16 hex,"id","key","at","ep","sig","name","user"}`; `sig` over `lightsout-knock-v1\n` + n + `\n` + target id + `\n` + at + `\n` + ep joined. Sent through Nostr, and as a mutable item with the key from the **target's** `sign`, salt `knock`. A computer looks for that item every 60 s, a phone only while the app is open and not on mobile data.
- An answer goes back the same way with `t` `here` and the same `n`. Knocks older than 90 s, or seen before (last 256 `n`), are dropped; at most 10 a minute are looked at.
- **Meeting**: both send `LO1` + the 8 bytes of `n` over UDP to every address of the other, every 200 ms for 12 s; the first address that a valid one came **from** is used.
- **Stream**: KCP (conv = first 32 bits of `n`, `nodelay` 1, 20 ms, resend 2, **congestion control on**, MTU 1200, window 256). In it TLS as in nearby (the knocking side is the client), then the service `reach`. Everything else are streams in it. A datagram of R3 (`0x81`) goes as it is.
- **No meeting within 12 s**: when one of them names a node both reach, `reach` through that node (R3). Else only messages (R8).
- **Nostr**: relays by default `relay.damus.io`, `nos.lol`, `relay.primal.net`, `nostr.mom`, `offchain.pub` over `wss`; four are kept open, the list is a setting. Events (NIP-01, Schnorr) are signed with a **new random key each**, content = base64 of the sealed bytes, tag `["p", x-only public key from the target's nostr secret]`. Kind `20445`: knock and `here` (not stored by relays). Kind `4455` with `["expiration", now + 7 days]` (NIP-40): a sealed job (R7) of at most 48 KiB; larger ones do not go this way.
- Subscription: `{"kinds":[20445],"#p":[own],"since":now-90}` and `{"kinds":[4455],"#p":[own],"since":last seen - 2 days}`. An event is checked (id, signature, size) before it is opened.
- **Switch** `internet`, off by default. Off: no DHT, STUN or relay traffic at all. A device never appears in a list because of R6 unless it is a friend, an own device, or was looked for by name.

## R7 — The node

- **Job** of a message: `J = hex SHA-256("lightsout-job-v1\n" + writer's person id + "\n" + receiver's person id + "\n" + message id)`.
- **Sealed job**: `0x01 ‖ 65-byte ephemeral P-256 point ‖ 12-byte nonce ‖ AES-256-GCM ciphertext ‖ 16-byte tag`; key = HKDF-SHA-256(ECDH secret with the receiver's **person key**, salt = the point, info `lightsout-mail-v1`, 32 bytes); additional data = the ASCII of J. Inside: `[32-bit length][JSON][media]`, JSON = `{"v":1,"person":card of the writer,"msg":<message of C4>,"sig":hex}`; `sig` by the writer's person key over `lightsout-mail-v1\n` + J. `media`: the bytes of a small file (at most 1 048 576), else empty.
- **Service `node`**, `args` and `accept` args `{"v":1,"node":bool}`, `quiet` 15 s, every relation is let in while `who` is not `nobody`:
  - `{"t":"put","job":J,"to":[device ids, 1–64],"till":s,"size":int}`, packets `0x90` (at most 65 536 bytes), `{"t":"end","job"}` → `{"t":"kept","job"}`, `{"t":"done", …}` when it is done already, or `{"t":"no","job","why":"full"|"limit"|"off"}`.
  - `{"t":"done","list":[D]}`, at most 100; `D` = `{"job":J,"by":device id,"key":base64 P-256 point,"at":s,"sig":base64}`, `sig` by the **device** key of `by` over `lightsout-done-v1\n` + J + `\n` + at. It counts only when `by` is one of the job's `to` and the signature is right; for an unknown job it is kept with its `by`.
  - Between nodes: `{"t":"have","jobs":[{"job","to","till","size"}],"done":[D]}`, in parts of at most 200; `{"t":"get","job"}` → `put`; `{"t":"claim","job"}`: "I am delivering this for 30 s", others wait; `{"t":"reg","list":[{"id","name","user","type","at":s,"ep":["ip:port"]}]}`, at most 128: devices with `who` = `everyone` seen in the last 10 min.
- **Registry**: a node keeps what other nodes sent (`reg`) for 10 min, at most 512, and never passes on an entry that it did not see itself (one step only).
- **Delivery**: when a device of `to` appears, the node claims the job, sends `put` to it, gets `done`, deletes the job, tells the other nodes and keeps `D` for 14 days (at most 10 000).
- **Limits**: storage 200 MiB by default (50, 200, 1000), 7 days for each job. From one stranger 20 jobs and 5 MiB, from one friend 200 and 50 MiB; no limit for own devices but the storage. Full: the oldest strangers' jobs go first; an own or friend's job never gives way to a stranger's.
- **Files**: `~/.config/ghostdesk/node/` (0700): `node.json` (switch, limit), `jobs/<J>` (0600: one line of JSON head, then the sealed bytes), `done.json`, `node.log`, `node.log.1` (512 KiB each).
- **Log line**: `{"at":ms,"ev":"on"|"off"|"kept"|"delivered"|"done"|"expired"|"refused"|"node"|"lost"|"passing","job":first 8 digits?,"device":code?,"why"?,"size"?}`. Never a name, text or address.

## R8 — Which way a message goes

1. As today to each device of the contact in reach (any route).
2. After 10 s still `waiting`: the job goes to the nodes in reach, at most 3: own, then friends', then others. The state stays `waiting`, with `held` as for an own computer (one tick).
3. After 30 s still without a `kept`, or when no node is in reach, and `internet` is on and the sealed job is at most 48 KiB: Nostr, once for each message.
4. A receiver takes the job into the chat as if it had come over a channel: a known message id is not shown again, but `done` is given every time. `done` reaching the writer makes the message `delivered`.

A receiver opens a job only from an accepted contact or a friend, or treats it as a first message (question as today), never from a blocked one; `done` is given in every case, so that nodes let go.

## R9 — The service `call`

- `args` `{"v":1,"call":16 hex,"mode":"call"|"screen","person":card}`; `accept` args `{"ring":bool}`. Mode `screen` only for OWN (`unpaired` otherwise): no ringing; the asked side is a computer or phone whose screen is to be seen. Mode `call`: friend or accepted contact; stranger `unpaired`, blocked `hidden`, contact with `talk` `off` → `off`, in a call `busy`. OWN is turned away with `invalid`.
- The caller opens a channel to every device of the contact in reach. `{"t":"take"}` from the first ends the others with `taken`; `{"t":"no"}` from one ends all with `declined`. 45 s without either: `timeout`.
- `{"t":"sdp","type":"offer"|"answer","sdp":≤ 60 000}`, `{"t":"ice","c":string ≤ 1000,"mid":string ≤ 16,"line":int}`. The caller offers after `take`; in mode `screen` the **asked** side offers.
- The offer always has three media lines in this order: sound, camera, screen, all `sendrecv`; what is not in use sends nothing. So nothing is negotiated again later. Sound Opus; pictures H.264 (constrained baseline) first, then VP8.
- `{"t":"media","mic":bool,"cam":bool,"screen":bool,"w":int?,"h":int?}` after each change; `w` and `h`: the size of the shared screen.
- `{"t":"ask","what":"screen"|"control"}` → `{"t":"say","what","yes":bool}`; `{"t":"stop","what"}` from either side. While `control` was said yes to **and** the asked side shares its screen, the service `remote` lets this one device in without a question, and it ends with the call or with `stop`.
- **Addresses**: host candidates always. With `internet` on also the two STUN servers of R6. When the channel runs over the route `reach`, each side binds a UDP socket on an own address, adds it as a candidate of the other side (`{"t":"ice"}`), and passes its datagrams through a stream of its own with `0x81`.
- `remote`, new kind `0x16` point: `[phase: 0 move, 1 down, 2 up][x 16 bit][y 16 bit]`, both as parts of 65 535 of the shared picture; droppable only for phase 0. A target without it ignores it (C5: unknown kind). `accept` args get `"point":bool`.
- Every end is `bye`: `ended`, `declined`, `timeout`, `taken`, `busy`, `off`, `connection`.

---

# Part A — finding devices

## Slice 1 — Version, contracts document, shared library

Contracts: all (copied). 

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts` | edit | version `3.1.0`; `versionCode` 23 |
| `icm/docs/reach.md` | create | R1 to R9 |
| `icm/docs/nearby-services.md`, `icm/docs/CONTEXT.md` | edit | one line that points to `reach.md` |
| `shared/reach/lo_reach.h`, `lo_seal.c`, `lo_trace.c`, `lo_find.c` | create | functions below |
| `shared/third_party/{monocypher,kcp,secp256k1}/`, `shared/third_party/README.md` | create | unchanged upstream files |
| `shared/CMakeLists.txt` (create), `linux/CMakeLists.txt` | edit | static library `lo_reach` |
| `android/app/src/main/cpp/{CMakeLists.txt,lo_jni.c}` | create | JNI |
| `A/reach/ReachNative.kt` | create | `object ReachNative` |
| `android/app/build.gradle.kts` | edit | `ndkVersion`, `externalNativeBuild` |
| `.github/workflows/{ci,release}.yml` | edit | NDK and CMake for the Android jobs |
| `linux/tests/test_reach_find.c`, `tests/fixtures/reach-find.json`, `.blocks/reach-vectors.py`, `.blocks/INDEX.md` | create / edit | vectors |

**Edit instructions**

1. Set the version in the four files. Leave `site/index.html` on 3.0.1 (`icm/_rules/08-git-and-release.md` §2).
2. Fetch and add unchanged, each with its licence file and a `cap-exception: ported upstream` header line where a file is over 500 lines: Monocypher 4.0.3 (`monocypher.{c,h}`, `optional/monocypher-ed25519.{c,h}`) from `github.com/LoupVaillant/Monocypher`, KCP 2.1.1 (`ikcp.{c,h}`) from `github.com/skywind3000/kcp`, libsecp256k1 v0.8.0 (only `src/`, `include/`, its `CMakeLists.txt`, without tests and benchmarks; modules `extrakeys` and `schnorrsig` on, all others off) from `github.com/bitcoin-core/secp256k1`. Write name, version, address, licence, and SHA-256 of the archive to `shared/third_party/README.md`. All three licences (BSD-2 or CC0, MIT, MIT) go with AGPL-3.0.
3. `lo_reach.h` declares, without any global state: `bool lo_find_keys(const char *user_folded, const char *code16, lo_find_t *out)` (fields `uint8_t f[32], sign_seed[32], sign_public[32], seal[32], nostr_secret[32], nostr_public[32]`), `size_t lo_seal(const uint8_t key[32], const uint8_t nonce[24], const uint8_t *in, size_t len, uint8_t *out, size_t cap)` and `size_t lo_open(const uint8_t key[32], const uint8_t *in, size_t len, uint8_t *out, size_t cap)` (0 on failure), `void lo_wipe(void *p, size_t n)`, `int lo_trace_outer(uint32_t out[2], int timeout_ms)` (count of router addresses in network byte order at TTL 2 and 3 that are private; -1 when sockets are refused). SHA-256 and HMAC-SHA-256: a small own file part in `lo_find.c`, checked by the vectors.
4. `lo_trace_outer`: `socket(AF_INET, SOCK_DGRAM)`, `IP_TTL`, `IP_RECVERR`, `sendto` 192.0.2.1:33434, `poll` for `POLLERR`, `recvmsg(MSG_ERRQUEUE)`, address from `SO_EE_OFFENDER`. Any failure: that hop counts as none.
5. Android: `ndkVersion = "28.2.13676358"`, `externalNativeBuild.cmake.path = file("src/main/cpp/CMakeLists.txt")`, which builds `liblo.so` from `shared/reach` and `shared/third_party` with `-Wl,-z,max-page-size=16384`. `ReachNative` loads `lo`; when that fails, `available` is false and every function returns null, and nothing crashes. JNI functions mirror step 3 with `ByteArray`. In both workflows add `"ndk;28.2.13676358" "cmake;3.31.6"` to an `sdkmanager` call before Gradle runs; install the same CMake locally with `~/Android/Sdk/cmdline-tools/latest/bin/sdkmanager "cmake;3.31.6"`.
6. `.blocks/reach-vectors.py` computes three vectors for `lo_find_keys` with Python's `hashlib` and the `cryptography` package, independently of the C code (users `faycal`, `nouhcc`, `Ünal é`; fixed codes), and compares or, with `--write`, writes `tests/fixtures/reach-find.json`. `test_reach_find.c` checks the same file, a seal and open round trip, and that one flipped bit fails.

**Do not touch** — `tailrtc/`, `shared/{TailOpus,MiniQr}*`, any `linux/src` file, `windows/`.

**Verification**

```bash
python3 .blocks/reach-vectors.py
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -R '^test_reach_find$'
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug :app:minifyReleaseWithR8; cd ..
unzip -l android/app/build/outputs/apk/debug/app-debug.apk | grep -c 'lib/.*/liblo.so'
node --experimental-default-type=module --test tests/version.test.mjs
```

Pass when: the block prints `"ok": true`; ctest 1 of 1; Gradle `BUILD SUCCESSFUL`; the count is 3; the version test has 0 failures.

**Line cap and boundaries** — own files under 300 lines each. `shared/reach` includes only the C library, POSIX sockets and `shared/third_party`; nothing from `linux/`.

**Context Sync and rollback** — `shared/CONTEXT.md` (library), `icm/_rules/11-stack-adapters.md` (NDK, CMake, third-party versions), `icm/docs/CONTEXT.md`.

## Slice 2 — Linux: search on every interface

Contracts: R1.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/nearby/tr_nearby_discovery.c` | create | `tr_nearby_discovery_main` (moved from `tr_nearby_devices.c`), `net_t` table |
| `linux/src/nearby/tr_nearby_beacon.{c,h}` | create | `tr_nearby_beacon_open/close/send/read/parse` |
| `linux/src/nearby/tr_nearby_scan.{c,h}` | create | `tr_nearby_scan_net` |
| `linux/src/nearby/tr_nearby_devices.c` | edit | loses the `discovery` part; `on_found` → `tr_nearby_found` |
| `linux/src/nearby/tr_nearby_mesh.{c,h}` | edit | new `tr_nearby_mesh_hint(n, addr, port)`; `probe_lan_once` stays |
| `linux/src/nearby/tr_nearby.{c,h}` | edit | `tr_nearby_scan_now`, `struct tr_nearby_search *search` |
| `linux/src/cli_nearby.c`, `linux/src/host/tr_host_nearby.c` | edit | `ghostdesk nearby scan`, `POST /api/nearby/scan` |
| `linux/tests/test_nearby_beacon.c` | create | |

**Edit instructions**

1. Move `tr_nearby_discovery_main` and its section into `tr_nearby_discovery.c`; the static `on_found` becomes `tr_nearby_found`, declared in the internal part of `tr_nearby.h`. No change of behaviour in this step; run `test_nearby*` once here.
2. Replace the one `ip` by a table of up to 8 entries `{uint32_t addr, mask; tr_mdns_t *own; tr_mdns_browse_t *browse; int beacon_fd; int64_t scanned_ms; bool answered;}`, compared every 5 s and at each wake with `tr_nearby_own_nets()`: a new address opens all three, a gone one closes them. When `tr_nearby_own_nets()` is empty, the loopback behaviour of today (`n->on_loopback`) stays, with one entry.
3. A netlink socket (`NETLINK_ROUTE`, groups `RTMGRP_IPV4_IFADDR | RTMGRP_LINK`) is added to the `poll` of the thread, so that a new hotspot is seen at once; without the socket, the 5 s look stays.
4. `tr_mdns_open_socket` joins the default route too; a browser must believe only packets of its own network: in the callback of each entry drop a found device whose address is not inside that entry's net (loopback excepted).
5. `tr_nearby_beacon_*`: exactly R1. `parse(const char *json, size_t len, char id[33], uint16_t *port)` is pure and refuses: more than 512 bytes, `v` not 1, `t` not `here`, an id that `tr_nearby_code()` refuses, port 0. After a valid one from another id: `tr_nearby_mesh_hint()`; it sets the hint due at once unless it was asked in the last 10 s, and wakes the thread.
6. `tr_nearby_scan_net(n, addr, mask, port)`: at most 254 hosts, non-blocking `connect`, `poll`, 50 at a time, 500 ms, stops when `n->stop_fd` is readable; every address that opened gets `tr_nearby_mesh_hint()`. It runs on a worker (`tr_nearby_spawn`), one at a time. The rule when it runs is that of R1.
7. `MESH_LAN_PROBES_PER_TICK` becomes 8, and the tick runs again at once while a hint is due.
8. `tr_nearby_scan_now(n)` starts the burst, the search of all nets and a tailnet look. `ghostdesk nearby scan` calls `POST /api/nearby/scan` (local key as the other nearby calls), waits up to 6 s and prints one line for each network: `192.168.0.0/24 (wlp2s0): beacon 2, search 3`, then the list of `ghostdesk nearby`. The counters are in the new object `search` of `GET /api/nearby`: `[{"net","interface","beacon","mdns","search"}]`.
9. Tests: `parse` with each refusal; two engines on loopback with mDNS off find each other by beacon; the same with the beacon off, by search on 127.0.0.0/24; an entry of another net is dropped.

**Do not touch** — `tr_nearby_guard.c` rules, `tr_nearby_tailnet.c`, `tr_ble*`, the format of mDNS and `hello`.

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -R '^test_(nearby|mdns_browse)'
unshare -rn sh -c 'ip link set lo up; ip link set lo multicast on; ip route add 224.0.0.0/4 dev lo; ctest --test-dir linux/build-full -R "^test_(mdns|nearby_beacon)$" --output-on-failure'
```

Pass when: every test passes; `test_nearby_beacon` is among them.

**Line cap and boundaries** — `tr_nearby_devices.c` about 390, `tr_nearby_discovery.c` about 230, beacon 180, scan 140, `tr_nearby.h` at most 499 (put the new prototypes in `tr_nearby_beacon.h` and `tr_nearby_scan.h`). `nearby/` may import `mdns/`, `util/`, `shared/`; not `host/` or `services/`.

**Context Sync and rollback** — `linux/CONTEXT.md` (new files, `nearby scan`), `icm/_rules/11-stack-adapters.md` (UDP 7445, `POST /api/nearby/scan`).

## Slice 3 — Android: search on every interface

Contracts: R1.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/nearby/NearbyBeacon.kt` | create | `internal class NearbyBeacon`, `internal fun parseBeacon` |
| `A/nearby/NearbyScan.kt` | create | `internal class NearbyScan` |
| `A/nearby/NearbySubnets.kt` | create | `InterfaceEntry`, `localInterfaceSubnets`, `nearbySubnets` (moved from `NearbyDiscovery.kt`), new `nearbyInterfaces()` |
| `A/nearby/NearbyDiscovery.kt` | edit | `round`, `restart` |
| `A/nearby/NearbyMesh.kt` | edit | `NearbyMeshCoordinator`: owns beacon and scan; `NearbyLanMesh.addHints(…, now)` |
| `AT/NearbyBeaconTest.kt` | create | |

**Edit instructions**

1. Move the three subnet symbols; `nearbyInterfaces()` returns `List<Pair<NetworkInterface, NearbySubnet>>` for the same entries, so own hotspots (`wlan1`, `ap0`, `swlan0`) are included.
2. `NearbyBeacon(worker, interfaces, own: () -> Pair<String, Int>?, onHeard: (InetAddress, Int) -> Unit)`: one `MulticastSocket(null)` for each interface address with `reuseAddress`, bound to `0.0.0.0:7445`, `joinGroup(InetSocketAddress(group, 0), networkInterface)`, `networkInterface = …`, `timeToLive = 1`; one daemon thread for each that reads. An interface that throws is skipped and logged once. `own()` null: nothing is sent, reading goes on. Sending follows R1. It runs only while the mesh `browse` is on or the phone is announced; the present `MulticastLock` of `NearbyDiscovery` is held in the same cases (no second lock).
3. `NearbyScan.run(subnet, port, onOpen)`: R1, 50 threads at most from a cached pool that ends after 10 s, `Socket.connect(…, 500)`. Rule when it runs as in R1; not on a network whose `NetworkCapabilities` has only cellular transport.
4. `NearbyMeshCoordinator`: `onHeard` and `onOpen` give `lanMesh.addHints(listOf(ip to port), now = true)`, which makes the target due at once unless it was asked in the last 10 s. `MESH_LAN_ASKS_MAX` becomes 8. `scanNow()` starts the burst and the scan of all subnets too. A network change (the present `scheduleRestart`) calls a new callback `onNetworkChanged`, on which the coordinator opens and closes sockets.
5. `NearbyDiscovery.round`: a device is hidden after **two** failed connections in a row, with `PROBE_MS` 2 000, not after one of 1 000. While one failed, it is asked again after 5 s instead of 20 s.
6. Tests: `parseBeacon` with the refusals of Slice 2 step 5; the due rule of `addHints(now = true)`; `NearbyScan` against two `ServerSocket`s on 127.0.0.2 and 127.0.0.3; a device survives one failed probe (`NearbyDiscovery`'s counting moved to a pure function `probeVerdict(misses, answered)`).

**Do not touch** — `NearbyTailnet.kt`, `Ble*`, `NearbyGuard.kt`, any screen.

**Verification**

```bash
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug
```

Pass when: `BUILD SUCCESSFUL`, `NearbyBeaconTest` in the report with 0 failures.

**Line cap and boundaries** — new files under 200 lines; `NearbyDiscovery.kt` falls to about 440. `nearby/` imports nothing from `ui/`.

**Context Sync and rollback** — `android/CONTEXT.md` (new files).

## Slice 4 — Linux: outer router, `reach` service

Contracts: R2, R3.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/nearby/tr_nearby_route.h` | edit | `TR_NEARBY_REACH = 3`, `TR_NEARBY_BLUETOOTH = 4`, `TR_NEARBY_ROUTES = 5`; `char via[33]` in `tr_nearby_route_t` |
| `linux/src/nearby/tr_nearby_guard.{c,h}` | edit | `tr_nearby_reach_key`, `tr_nearby_key_is_reach`, `tr_nearby_dial_allowed` |
| `linux/src/nearby/tr_nearby_discovery.c` | edit | outer networks in the table |
| `linux/src/nearby/tr_reach.{c,h}`, `tr_reach_stream.c`, `tr_reach_pass.c` | create | service `reach` |
| `linux/src/nearby/tr_nearby_tls.c` | edit | `tr_nearby_dial` for `TR_NEARBY_REACH` |
| `linux/src/nearby/{tr_nearby_send,tr_nearby_receive,tr_nearby_mesh,tr_nearby_devices,tr_nearby}.c`, `tr_nearby.h`, `tr_nearby_channel.h` | edit | listed below |
| `linux/src/host/tr_host_nearby.c` | edit | `"via":"reach"`, `"through"` |
| `linux/tests/test_reach.c` | create | |

**Edit instructions**

1. Route table: insert `TR_NEARBY_REACH` before Bluetooth, name `reach`; fix the loops that count to `TR_NEARBY_BLUETOOTH` (`tr_nearby_routes_bt_only`) and every array of `TR_NEARBY_ROUTES`. `grep -rn 'TR_NEARBY_BLUETOOTH\|TR_NEARBY_ROUTES' linux/` lists all places; each must be looked at.
2. `tr_nearby_reach_key(const char *id)`: `htonl(fnv1a32(id) & 0x00FFFFFF)`, never 0: a guard key in 0.0.0.0/8, so that strikes count for each device and never for an address. `tr_nearby_accept_conn` lets it in like the Bluetooth key, without `may_connect`.
3. Outer networks (R2): when own nets changed, a worker calls `lo_trace_outer()`; each result becomes a table entry with `outer = true`, no mDNS, no beacon, only the search. `tr_nearby_dial_allowed(n, addr)` = `tr_nearby_peer_allowed()` or inside an outer entry. Use it in `probe_lan_once`, `tr_nearby_heard_lan`, `tr_nearby_mesh_tick_lan` and `tr_nearby_found`; **not** in `may_connect`. Setting `nearbyOuter` (bool, default true) in `settings.json` through `tr_settings`.
4. `tr_reach.c`: the service, added in `tr_nearby_start` right after `friend`. `tr_reach_want(n)`, called after each change of the list and every 10 s: opens `reach` channels as R3 "who opens it" says. For (a): devices whose LAN route is in an outer network. Reopening after an ending: 5, 10, 20 … 300 s.
5. `tr_reach_stream.c`: `int tr_reach_dial(tr_nearby_t *n, const char *through, const char *to, int64_t deadline)` returns one end of a `socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC)`; the other end is served by one pump thread for each channel that polls all stream ends, turns bytes into `0x80` and keeps the window of R3. An incoming `open` makes a socketpair and gives one end to `tr_nearby_accept_conn(n, fd, tr_nearby_reach_key(from or the channel's device))`. `getpeername` on it fails: the present code must treat that as "no address" (`ask->addr` = the key).
6. `tr_reach_pass.c`: `open` with `to`: only when this computer is a node (`tr_reach_set_node(n, bool)`, false until Slice 20) **or** both ends are OWN or FRIEND here; else `shut` `limit`. Byte counting for the 512 KiB/s of strangers: a token bucket for each channel.
7. Listing: `list` entries and the channel's own device get the route `reach` with `via` = "" (direct) or the device id passed through. A device that is only claimed is listed after a `hello` through a stream proved its key, by the present mesh code with `tr_reach_dial`. When the channel ends, its routes go.
8. Raise `TR_NEARBY_SERVICES_MAX` to 16, `GD_SERVICES_MAX` to 16, `TR_NEARBY_CHANNELS_MAX` to 48, `TR_NEARBY_CHANNELS_PER_DEVICE` to 8.
9. `/api/nearby` and the hub device object get `"through":<name or "">`; the CLI prints ` · Through <name>`.
10. Tests (`test_reach.c`, three engines on loopback; test hook `tr_nearby_test_outer(addr, mask)` marks 127.0.9.0/24 as outer): B dials A in the "outer" net, A lists B by `reach`, A opens `chat`-like test service to B; C reaches B through A as a node; strangers' limit; a stream that is never read does not block another one; a stream to a device that is gone gets `gone`; TLS key of the far end is checked, not the node's.

**Do not touch** — incoming address rules in `may_connect`; `tr_ble*`; the wire format of other services.

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'
```

Pass when: all pass, `test_reach` among them.

**Line cap and boundaries** — `tr_reach.c` 300, `tr_reach_stream.c` 380, `tr_reach_pass.c` 200; `tr_nearby.h` stays under 500: struct members only as `struct tr_reach *reach;`. `tr_nearby_receive.c` and `tr_nearby_devices.c` gain at most 15 lines.

**Context Sync and rollback** — `linux/CONTEXT.md`; `icm/docs/nearby-services.md` B6 and "Nearby peers" (one line each, pointing to `reach.md`).

## Slice 5 — Android: outer router, `reach` service

Contracts: R2, R3.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/reach/{ReachService,ReachStreams}.kt` | create | `class ReachService : NearbyServiceHandler`, `class ReachStream` |
| `A/nearby/NearbyDiscovery.kt` | edit | `NearbyRouteKind.REACH` before `BLUETOOTH`; `NearbyRoute.via` |
| `A/nearby/{NearbyMesh,NearbyAsk,NearbyTransfer,NearbyGuard,NearbyListener,NearbyHub}.kt` | edit | below |
| `A/nearby/NearbySubnets.kt` | edit | `outerSubnets()` |
| `A/data/Models.kt` | edit | `AppSettings.lookBehindRouter: Boolean = true` |
| `A/ui/hub/HubDevices.kt` | edit | `hubBadge` |
| `AT/ReachTest.kt` | create | |

**Edit instructions**

1. `outerSubnets()`: `ReachNative.traceOuter()` on the worker after a network change; filter as R2; empty when the library is missing or the switch is off.
2. `NearbyLanMesh` and `askWhoLan` get `dialable: () -> List<NearbySubnet>` = own + outer; `NearbyGuard.enter` keeps own subnets only. Outer subnets are searched by `NearbyScan` as in R2.
3. `ReachStream` = two bounded pipes (1 MiB window) wrapped in the present `StreamSocket(source, sink) { shut }`. Incoming: `listener.track(socket, guard.enterReach(deviceId))`; add `PeerKey.Reach(id)` to `NearbyGuard` beside `Bluetooth`, with the same visit limits.
4. `ReachService` mirrors Slice 4 steps 4 and 7; a phone never passes on (`node` false).
5. Dialling: in `NearbyTransfer.kt`'s private `reach(…)`, a route of kind `REACH` asks `ReachService.dial(via, id)`. Order by `ordinal`, so `REACH` stands before `BLUETOOTH`; look at every `when` over `NearbyRouteKind` and every `routes.all { it.bluetooth }`.
6. `hubBadge`: `REACH` with a non-empty `via` → `Through <name>`; else null.
7. While a `reach` channel to an outer device is wanted, `NearbyService` keeps the app alive as it does today for receiving; no new notification.
8. Tests: two `ReachService`s over in-memory channels: stream both ways, window (writer blocks at 1 MiB until `more`), `gone`, order of routes, `isNearbyAddress` unchanged for incoming.

**Do not touch** — `ui/` other than `HubDevices.kt`, `BleLink.kt`.

**Verification**

```bash
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug
```

Pass when: `BUILD SUCCESSFUL`, `ReachTest` 0 failures.

**Line cap and boundaries** — both new files under 350. `reach/` may import `nearby/`; `nearby/` knows `reach/` only through an interface `ReachDial` declared in `nearby/`.

**Context Sync and rollback** — `android/CONTEXT.md`.

## Slice 6 — Isolated network test `reach-e2e`

Contracts: R1, R2, R3.

**Files and symbols** — `.blocks/reach-e2e.py` (create), `.blocks/reach_net.py` (create, helper), `.blocks/INDEX.md` (edit), `.github/workflows/ci.yml` (edit: run it in the Linux job after `ctest`).

**Edit instructions**

1. `reach_net.py`: inside `unshare -rn` (and `-m`, `/run` as tmpfs, as `nearby-e2e.py` does) builds named network namespaces with veth pairs and bridges: `outer` 192.168.1.0/24, a router with NAT (`nft` masquerade) to `inner` 192.168.0.0/24. veth has no hardware, so `tr_nearby_is_lan` refuses it: set the environment variable `GHOSTDESK_TEST_LAN_IF=<prefix>`, read **only** in builds with `-DGHOSTDESK_TEST_HOOKS=ON`; add that CMake option in this slice (default OFF, never in a package).
2. Stories, each a function with its own hosts, run in parallel when `--jobs` allows: `two-nets` (one host with two interfaces finds a host on each), `no-multicast` (`nft` drops 224.0.0.0/4: found by search), `two-routers` (inner host finds the outer one within 15 s, both list each other, a chat message each way, a file of 2 MiB from outer to inner), `hotspot` (default route through one interface, the friend on the other).
3. Prints one JSON object `{"ok":bool,"stories":{name:{"ok","seconds","why"?}}}`; the whole run ends within 90 s; exits 77 with `"skipped"` when user namespaces are not allowed.
4. First run it against the 3.0.1 binary in `/usr/bin/ghostdesk` copied to the scratch folder: `two-nets`, `no-multicast`, `two-routers` and `hotspot` must **fail** there. Write that result into `changes.md`: it proves the causes of findings F1.

**Do not touch** — `linux/src` other than `tr_nearby_is_lan` for the hook.

**Verification**

```bash
cmake -S linux -B linux/build-hooks -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF -DGHOSTDESK_TEST_HOOKS=ON && cmake --build linux/build-hooks
python3 .blocks/reach-e2e.py --bin linux/build-hooks/ghostdesk-cli
! strings linux/build-full/ghostdesk | grep -q GHOSTDESK_TEST_LAN_IF
```

Pass when: `"ok": true` with four stories, and the last command exits 0.

**Line cap and boundaries** — each block under 350 lines. **Context Sync** — `.blocks/INDEX.md`, `tests/CONTEXT.md`, `icm/_rules/11-stack-adapters.md` (command).

---

# Part B — people

## Slice 7 — Linux: friends are people

Contracts: R4.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/nearby/tr_nearby_friends.{c,h}` | edit | `tr_nearby_friend_t` (+`person`, `card`, `ver`, `dev`, `gone`), store only |
| `linux/src/nearby/tr_nearby_friends_file.c` | create | version 1 and 2, joining |
| `linux/src/nearby/tr_nearby_friend_service.c` | create | `judge`, `on_open`, ops of R4, requests |
| `linux/src/services/gd_friends.{c,h}` | create | hub state and actions |
| `linux/src/services/{gd_services,gd_sync_records}.c` | edit | `gd_services_friend`, records `f`, `q` |
| `linux/src/nearby/tr_nearby_text.c`, `tr_nearby_notify.c` | edit | notification of a request |
| `linux/src/cli_nearby.c` | edit | `ghostdesk nearby friends`, `… friends accept\|refuse <code>` |
| `linux/tests/{test_nearby_friends,test_sync}.c` | edit | |

**Edit instructions**

1. Store and file as in R4. `tr_nearby_friends_find(f, id, out)` finds by device id **or** by a card that names it. `tr_nearby_friends_add` takes the card when there is one and joins entries. Each change raises `ver` and sets `dev`. Keep `tr_nearby_friends_list` returning only entries that are not `gone`. The card is a heap pointer; the store owns it and `list` returns copies freed by `tr_nearby_friends_list_free`.
2. `prune`: an entry ends when **its person** has a paired device; a removed device only leaves the match, not the person.
3. Service: ops and answers of R4. `welcomes`, relation and `revoked` go through `tr_nearby_is_friend`, so all devices of the person count at once.
4. Requests are not `prompts`: they are state. `POST /api/hub/friend` ops: `ask {id}`, `accept {key}`, `refuse {key}`, `cancel {key}`, `end {key}`, `remote {key,on}`; `key` = person id, or the device id when there is no person. Old calls with a device id still work.
5. Hub state gets `"friends":[{"key","user","name","code","online":bool,"remote":bool,"devices":[device ids],"old":bool}]`, `"asked":[{"key","user","name","code","at"}]`, `"asks":[…]`; `old` = no card. Each device object gets `"person":key|""` and `"ask":"none"|"sent"|"got"`.
6. Notification: title "<username> wants to be friends", text "<device name> · <code>", buttons `Accept` and `Refuse`; one for each person; gone when answered on any own device (the record `q` with `gone`).
7. Existing friends without a card: when one appears, open `friend` `{"op":"card"}` once in a day; `invalid` leaves it as it is.
8. Tests: version 1 file with two devices of one person → after a card one entry, `remote` kept; accept on A2 makes the asker a friend on A1 through `sync`; request outlives a restart; `yes` that nobody asked for is refused; older peer still gets the 60 s question; a removed device of a friend's card.

**Do not touch** — `gd_chat_contacts.c` rules of C4, account pairing, `tr_nearby_trust.c`.

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -R '^test_(nearby|sync|person|chat|host_hub)'
python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli --chat
```

(Build `linux/build-headless` first with the command of `icm/_rules/11-stack-adapters.md`.) Pass when: all tests pass and the block prints `"ok": true`.

**Line cap and boundaries** — store 260, file 300, service 330, `gd_friends.c` 260; `gd_services.c` loses `gd_services_friend`'s body. `nearby/` does not import `services/`.

**Context Sync and rollback** — `icm/docs/nearby-services.md` C2 (points to R4), `linux/CONTEXT.md`. Rollback also needs the kept copy `nearby-friends.json.v1`, written once before the first save of version 2.

## Slice 8 — Android: friends are people

Contracts: R4.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `A/nearby/NearbyFriends.kt` | edit | `NearbyFriend`, new `NearbyFriendAsk`, store version 2 |
| `A/nearby/NearbyFriendService.kt` | create | `NearbyFriendService` (moved), ops of R4 |
| `A/nearby/NearbyHub.kt` | edit | `addFriend`, `acceptFriend`, `refuseFriend`, `endFriend`; `val asked`, `val asks: StateFlow` |
| `A/nearby/NearbyNotifications.kt` | edit | request notification |
| `A/chat/{SyncService,SyncStore}.kt` | edit | records `f`, `q` |
| `android/app/src/sharedTest/java/com/ghostdesk/android/NearbyFriendsTest.kt`, `AT/SyncTest.kt` | edit | |

**Edit instructions** — the same rules as Slice 7 steps 1 to 4 and 6 to 8 in Kotlin: `friends.json` version 2 with a kept `friends.json.v1`; `NearbyFriends.find(deviceId)` also by card; `NearbyFriend.key: String` = person or device id; requests in the same file. The notification uses the channel of present requests with the actions `Accept` and `Refuse`, id from the person's key, and is taken away when the request goes. `NearbyInteropTest` (run by `nearby-e2e --android`) gets one case: ask, `waiting`, accept from the host, both friends.

**Do not touch** — `ui/` (Slice 10), `NearbyTrust.kt`.

**Verification**

```bash
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug; cd ..
JAVA_HOME=/home/faycal/Android/jdk python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli --android
```

Pass when: `BUILD SUCCESSFUL` and `"ok": true`.

**Line cap and boundaries** — store 260, service 220. **Context Sync** — `android/CONTEXT.md`.

## Slice 9 — Desktop: people in the list

Contracts: R4 (state of Slice 7 step 5).

**Files and symbols** — `desktop/src/ui/devices/{deviceModel.ts,DeviceList.tsx}` (edit), `PersonPage.tsx` (create), `desktop/src/ui/{nav.ts,shell/Shell.tsx,parts/Icon.tsx}` (edit), `desktop/src/shared/api.ts`, `desktop/src/main/calls.ts` (edit: `friendAccept`, `friendRefuse`, `friendCancel`, all by `key`), `desktop/src/ui/requests/Requests.tsx` (unchanged for old prompts), words in nine languages through `.blocks/i18n-add.py`, `desktop/test/devices.test.tsx`, `icm/docs/ui-kit.md`.

**Edit instructions**

1. `peopleGroups(app)` in `deviceModel.ts` returns the groups: `Requests` (from `asked`), `My devices` (devices, as today), `Friends` (one row for each entry of `hub.friends`), `Nearby` (strangers grouped by `person`, else by device id; two devices of one person are one row; without username the device name). A stranger's row that is only a username claim shows the code of its first device.
2. Row of a friend: `lead` `Avatar` with presence (`on` when any device is online), title = username, else device name; text: `Online`, or `Offline`, or `Through <name>`; end: `Badge` of unread. A click opens `PersonPage`.
3. Row of a stranger: end = `IconButton` `personAdd`, label "Add {name} as a friend" → `friendAsk`. While asked: text "Asked · waits for an answer", end = `IconButton` `close`, label "Take the request back".
4. Row in `Requests`: text "Wants to be friends", end = `IconButton` `check`, label "Accept {name}", then `IconButton` `close`, label "Refuse {name}".
5. `PersonPage`: `PageHead` with `Avatar`, name, state, `Menu` (`Remove friend`, danger, with the present `Dialog` text); body: `Card` "Devices" with one `Row` for each device (Tile, device name, state) → the present `DevicePage`; `Card` with `SwitchRow` "May control my devices without asking" (`friendRemote`). Buttons above: `Chat`. In `DevicePage` the head line of a device of somebody else is `<username> · <state>`.
6. New icons `personAdd`, `check` as 24-unit lines of 1.75 in `PATHS` (`check` only if it is not there).
7. Tests: nouh with two devices gives one row; a request shows two named buttons; long names; a friend with `old` shows "Update the app on {name}'s device." on the page.

**UI** — Sibling: `desktop/src/ui/devices/DeviceList.tsx`, `DevicePage.tsx` · Recipe: List, Detail · Components: `Row`, `Avatar`, `IconButton`, `Badge`, `Card`, `SwitchRow`, `Menu`, `Dialog`, `Empty`. Strings: the quoted ones above, keys `desk.requests`, `desk.wantsFriend`, `desk.addFriend`, `desk.askedFriend`, `desk.takeBack`, `desk.acceptFriend`, `desk.refuseFriend`, `desk.devicesOf`, `desk.friendControl`, `desk.through`. States: no friends → group is not shown; nothing at all → the present `Empty`.

**Do not touch** — chat pages, `web/`.

**Verification**

```bash
(cd desktop && bun install --frozen-lockfile && bun run types && bun test && bun run build)
python3 .blocks/desktop-shots.py --out dist/shots/people --sizes 1180x760,420x640
python3 -I icm/_tools/check_ui.py --base main --tokens web/tokens.css 'android/app/src/main/java/com/ghostdesk/android/theme/*.kt' 'android/app/src/main/java/com/ghostdesk/android/ui/ghost/*.kt' web/ghost.js web/ghost.css site/index.html
```

Pass when: 0 test failures; the block reports no error, overflow or small target; `"ok": true`.

**Line cap and boundaries** — `PersonPage.tsx` under 160, `DeviceList.tsx` under 200 (rows of people in a new `PeopleRows.tsx`). `ui/` imports only `shared/` and `web/`. **Context Sync** — `desktop/CONTEXT.md`, `icm/docs/ui-kit.md` (Avatar: also people in the device list).

## Slice 10 — Android: people in the list

Contracts: R4.

**Files and symbols** — `A/ui/hub/HubDevices.kt` (edit: `HubPerson`, `hubGroups`), `A/ui/hub/PersonCard.kt` (create), `A/ui/hub/PersonSheet.kt` (create), `A/ui/hub/{HubScreen,HubViewModel,StrangerSheet}.kt`, `A/AppNav.kt` (edit), `A/ui/share/ShareTargetDialog.kt`, `A/ui/tv/TvHome.kt` (edit only where `HubGroup` changed), `AT/HubDevicesTest.kt`, `android/app/src/androidTest/java/com/ghostdesk/android/MainScreensTest.kt` (edit).

**Edit instructions**

1. `data class HubPerson(key, name, code, online, asked: Ask, items: List<HubItem>)`, `enum class Ask { NONE, SENT, GOT }`; `HubGroup.items` becomes `entries: List<HubEntry>` with `sealed interface HubEntry` (`HubItem`, `HubPerson`). Groups in this order: `Requests`, `My devices`, `Friends`, `Nearby`, `Saved computers`. Grouping by person key as in Slice 9 step 1. `ShareTargetDialog` and `TvHome` keep devices: they use a new `hubDevices(groups)`, where a friend's device is titled `<device> · <username>`.
2. `PersonCard`: the frame of `DeviceCard` with `Avatar` (44dp) in place of the tile; name; `StatusLine` text as in Slice 9; at the end `IconButton` `Icons.Outlined.PersonAdd` ("Add <name> as a friend"), or `Icons.Outlined.Check` ("Accept <name>") and `Icons.Outlined.Close` ("Refuse <name>"), or for `SENT` only `Icons.Outlined.Close` ("Take the request back"). Every target 48dp.
3. Tap: friend → `PersonSheet` (`AppSheet`): head with `Avatar`; tile `Chat`; rows of devices (`ActionRow`, opens the present `DeviceSheet`); switch "May control my devices without asking"; `Remove friend` last with the present question. Stranger → the present `StrangerSheet`.
4. Tests: pure `hubGroups` cases of Slice 9 step 7; a screen test finds the three buttons by name.

**UI** — Sibling: `A/ui/hub/DeviceCard.kt`, `DeviceSheet.kt` · Recipe: List, Sheet · Components: `Avatar`, `StatusLine`, `AppSheet`, `ActionTile`, `ActionRow`, `AlertDialog` with `dialogHairline()`. Strings as in Slice 9, in English. `tvFocus()` on the new buttons.

**Do not touch** — `ui/chat`, `nearby/`.

**Verification**

```bash
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug :app:assembleDebugAndroidTest; cd ..
python3 .blocks/android-shots.py --out dist/shots/android-people
```

Pass when: `BUILD SUCCESSFUL`; the block reports 0 failed screen tests; pictures looked at beside the present list.

**Line cap and boundaries** — each new file under 200. `ui/` may import `nearby/`; not the other way round. **Context Sync** — `android/CONTEXT.md`.

## Slice 11 — QR codes: host and desktop

Contracts: R5.

**Files and symbols** — `linux/src/nearby/tr_nearby_qr.{c,h}` (create: `tr_nearby_qr_show`, `_hide`, `_take`), `linux/src/nearby/{tr_nearby_wire.{c,h},tr_nearby_receive.c,tr_nearby_friend_service.c}` (edit: message `join`, field `token`), `linux/src/host/tr_host_nearby.c` (edit: `POST /api/nearby/qr {"kind"}` → `{"text","until","rows":[strings of 0 and 1]}` from `shared/MiniQr.c`, `POST /api/nearby/qr-hide`), `linux/tests/test_nearby_qr.c` (create), `desktop/src/ui/parts/QrCode.tsx`, `desktop/src/ui/settings/AddCode.tsx` (create), `Settings.tsx`, `calls.ts`, `api.ts`, `DeviceList.tsx`, words, `desktop/test/settings.test.tsx` (edit), `icm/docs/ui-kit.md`.

**Edit instructions**

1. `tr_nearby_qr.c`: one shown code for each kind, rules of R5; `tr_nearby_qr_take(q, kind, token, now)` true once, then wiped. `join` is served in `handle()` before the offer code, and only over LAN, direct, tailnet or reach, not Bluetooth; it is refused with `invalid` without an account here. The answer frame is wiped with `explicit_bzero` after sending; the secret is never logged.
2. The endpoints need the local key as all `/api/nearby` posts. `a` in the text: own LAN addresses first, then Tailscale.
3. `QrCode`: an SVG of the rows with a quiet zone of 4 modules, black on white in both themes (scanners need it), 220 px, `role="img"`, label "QR code to add {name}".
4. Settings page `code`, icon `qr`, title "Add by QR code": `Tabs` "Add a friend" | "Add my own device"; below the code the line "Scan it with Lightsout on a phone. It works once, for 5 minutes."; when it ends: `Button` "Show a new code". The second tab without an account: the text "Set a username and passkey first." and a `Button` to the account page. Leaving the page hides the code. The list of devices gets an action `qr` in its bar that opens this page.
5. Tests: token once, wrong token, five wrong ones, after 5 min (clock hook), `join` without account, over Bluetooth.

**UI** — Sibling: `desktop/src/ui/settings/DirectLink.tsx` · Recipe: Settings · Components: `Card`, `Tabs`, `Button`, new `QrCode` (shape the app does not have). Icon `qr` added to `PATHS`.

**Do not touch** — the tokens of `tr_local_auth`, `ghostdesk link`.

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -R '^test_nearby'
(cd desktop && bun run types && bun test && bun run build)
```

Pass when: 0 failures.

**Line cap and boundaries** — `tr_nearby_qr.c` 220; `tr_nearby_receive.c` must stay under 500: move `space_problem` and `run_request` to a new `tr_nearby_receive_files.c` first. **Context Sync** — `linux/CONTEXT.md`, `desktop/CONTEXT.md`, `icm/_rules/11-stack-adapters.md` (routes).

## Slice 12 — QR codes: Android scan and show

Contracts: R5.

**Files and symbols** — `android/gradle/libs.versions.toml`, `android/app/build.gradle.kts` (edit: `com.google.zxing:core` 3.6.0), `android/app/src/main/AndroidManifest.xml` (edit: `lightsout://add` as VIEW), `A/nearby/{NearbyQr,NearbyJoin}.kt`, `A/ui/qr/{QrScanScreen,QrShowScreen}.kt` (create), `A/{AppNav,AppRoutes,MainActivity}.kt`, `A/ui/hub/HubScreen.kt`, `A/ui/account/AccountScreen.kt`, `A/ui/settings/SettingsTab.kt` (edit), `AT/NearbyQrTest.kt` (create).

**Edit instructions**

1. `NearbyQr`: `parse(text): QrAdd?` and `text(…)`, strict: unknown `v` or `k`, wrong id, more than 4 addresses, or a public address (not `isShareableIpv4`) → null. Holds the shown token as Slice 11 step 1.
2. `NearbyJoin.join(add)`: R5 `d`; saves through the present `applyAccount` path; refuses when an account exists ("This phone already has an account.").
3. Scan screen: CameraX `PreviewView` and `ImageAnalysis` (keep only latest), ZXing `QRCodeReader` on the Y plane; the first valid code stops the camera. States: permission missing → `GhostState` "Lightsout needs the camera to scan." with `Allow camera`; a code that is not ours → "This is not a Lightsout code."; working → "Adding <username>…"; done → back to the hub with "You and <username> are friends." or "This phone is now one of your devices."
4. A `lightsout://add` link from another app shows a question first ("Add <username> as a friend?"), kind `d` from a link is refused: only the own scanner may join an account.
5. Show screen: `Segments` of Slice 11 step 4, same words. Entries: the `+` of the hub becomes a menu `Scan a QR code`, `Show my QR code`, `Add by link`; the first-start account screen gets `Scan from another device`. A TV shows but does not scan.
6. Tests: parse and text round trip with the host's text as fixture (`tests/fixtures/qr-add.json`, also used by `test_nearby_qr.c`).

**UI** — Sibling: `A/ui/account/AccountScreen.kt` · Recipe: Detail · Components: `PageBar`, `Segments`, `GhostState`, `Button`.

**Do not touch** — `UrlParser.kt`.

**Verification**

```bash
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug :app:minifyReleaseWithR8
```

Pass when: `BUILD SUCCESSFUL`, `NearbyQrTest` 0 failures.

**Line cap and boundaries** — each new file under 220. **Context Sync** — `android/CONTEXT.md`.

---

# Part C — talking

## Slice 13 — Channels: Linux and desktop

Contract, added to C6 of `icm/docs/nearby-services.md` in this slice:

- Each channel in a `status` answer has `"locked":bool`. `status` and `join` are let in for **every** relation while `who` is `everyone`; with `paired` OWN and FRIEND. `invite` as today.
- `join` to an open channel is let in; to a locked one the owner is asked (present question, 60 s): refusals `declined`, `timeout`. A device that the owner removed (`kicked`) is asked for each time, also in an open channel, until the channel ends.
- `{"t":"lock","on":bool}` from the owner to all after each change. Older versions leave `locked` out: open; an older owner still answers a stranger `unpaired`.
- A stranger's callsign is shown with its device code in the owner's member list only.

**Files and symbols** — `linux/src/services/{gd_walkie.c (judge, on_open), gd_walkie_channel.c, gd_walkie_page.c, gd_walkie_internal.h}`, `linux/tests/test_walkie.c`, `icm/docs/nearby-services.md` (C2 table, C6), `desktop/src/ui/walkie/{Lobby,Channel}.tsx`, `desktop/src/shared/{api.ts,hub/walkie-model.js}`, `desktop/src/main/calls.ts`, words, `desktop/test/walkie.test.tsx`, `tests/hub-walkie.test.mjs`.

**Edit instructions**

1. `struct gd_walkie`: `bool locked; char kicked[MEMBERS][ID_LEN + 1]`. Judge for `join`: `ended`, `full`, `slow` as today; then `TR_NEARBY_ASK_OWNER` when locked or kicked, else let in. After the owner's yes `judge` runs again (C1): remember the yes for this device until its `on_open` or 10 s, or it would ask for ever.
2. The switch `on`: `status` and `join` no longer need it. It now means "Tell me about new channels nearby" and is on when `walkie.json` has no choice yet. The scan asks strangers too: `gd_walkie_look` uses all listed devices while `who` is `everyone`; `gd_walkie_known` stays for `invite`.
3. Actions: `walkie/create {name, locked}`, `walkie/lock {on}` (owner only, else 409 "Only who opened the channel can lock it."). State: `locked` in `channel` and in each of `channels`.
4. Desktop: the dialog of a new channel gets a `SwitchRow` "Ask me before someone joins"; a locked channel's row shows icon `lock` and the button "Ask to join"; while asked: "Waiting for {name}…"; refused: the present note words, "{name} did not let you in."; the owner's channel page has the same `SwitchRow`. The question at the owner: "{callsign} wants to join {channel}", buttons `Let in`, `Refuse`, through the present `Requests`.
5. Remove the off page of the walkie-talkie: the lobby is always shown; the switch moves to the end of the list with the new words.
6. Tests: stranger joins an open channel; locked asks, yes lets in once; kicked is asked for; `who` `paired` hides from strangers; an old `status` without `locked`.

**UI** — Sibling: `desktop/src/ui/walkie/Lobby.tsx` · Recipe: List · Components: `Row`, `SwitchRow`, `Dialog`, `Button`, `Icon`. New icon `lock` in `PATHS` when it is missing.

**Do not touch** — sound, codec, floor rules; `gd_walkie_direct_over` (3.0 devices may still call).

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -R '^test_(walkie|walkie_room|chat)$'
node --experimental-default-type=module --test tests/hub-walkie.test.mjs
(cd desktop && bun run types && bun test && bun run build)
```

Pass when: 0 failures. **Line cap** — `gd_walkie.c` is at 435: move `judge` and what it needs to a new `gd_walkie_judge.c`. **Context Sync** — `linux/CONTEXT.md`, `icm/docs/ui-kit.md` if an icon is new.

## Slice 14 — Channels: Android

Contract: C6 as changed by Slice 13.

**Files and symbols** — `A/walkie/{WalkieService,WalkieLine}.kt`, `A/ui/walkie/{WalkieLobby,WalkieChannelView,WalkieOptions,WalkieScan}.kt`, `A/ui/nearby/PromptDialog.kt`, `A/walkie/WalkieWords.kt`, `A/data/Models.kt` (`walkieOn` default `true`; a stored choice stays), `AT/WalkieTest.kt`, `android/app/src/androidTest/java/com/ghostdesk/android/WalkieScreensTest.kt`.

**Edit instructions** — Steps 1, 2 and 6 of Slice 13 in Kotlin: `locked`, `kicked: MutableSet<String>`, `allowed: Pair<String, Long>?` in `WalkieService`; `judge` returns `AskOwner` for a locked channel. Screen: `NewChannelDialog` gets the line with `Switch` "Ask me before someone joins"; its text becomes "Everyone nearby can see its name."; `ChannelCard` shows `Icons.Outlined.Lock` before a locked name and the button `Ask to join`; `WalkieChannelView` shows the switch to the owner; `LobbyView` loses the off state and the button "Turn it on"; the switch in `WalkieOptions` says "Tell me about new channels nearby". `PromptDialog` for `walkie` `join`: title "<callsign> wants to join <channel>", buttons `Let in`, `Refuse`.

**UI** — Sibling: `A/ui/walkie/WalkieLobby.kt` · Recipe: List · Components: `SettingSwitchRow` for the option, `AlertDialog`, `PromptDialog`.

**Do not touch** — `WalkieSound.kt`, `WalkieCodec.kt`, `ui/chat`.

**Verification**

```bash
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug :app:assembleDebugAndroidTest
```

Pass when: `BUILD SUCCESSFUL`, `WalkieTest` 0 failures. **Line cap** — `WalkieService.kt` at 492: move `judge` to `WalkieJudge.kt`. **Context Sync** — `android/CONTEXT.md`.

## Slice 15 — Linux: service `call`, signalling

Contracts: R9 (without its screen and control sentences, which are Slice 19), R3 kind `0x81`.

**Files and symbols** — `linux/src/services/{gd_call.c,gd_call_page.c,gd_call_bridge.c,gd_call.h,gd_call_internal.h}` (create), `gd_services.c` (edit: weak `gd_call_new`, `gd_call_serve`), `linux/src/services/gd_chat_contacts.*` read-only through the present `gd_walkie_people_t` functions, moved to `gd_services.h` as `gd_people_t`, `linux/src/nearby/tr_nearby_text.c` (edit: a ringing call), `linux/tests/test_call.c` (create), `linux/src/nearby/tr_reach_stream.c` (edit: datagram callback).

**Edit instructions**

1. One call at a time: `{state: idle|ringing_out|ringing_in|open, id, contact, device, mode, since, links[TR_NEARBY_DEVICES_MAX]}`, own mutex, a tick thread for 45 s. `judge` as R9; `answer_args` `{"ring":true}`.
2. The host carries sound and pictures **not** itself: it hands `sdp`, `ice` and `media` on. State `services.call`: `{"state","id","contact","name","device","incoming","since","media":{…},"theirs":{…},"why","seq":int,"signals":[{"n":int,"type":"sdp"|"ice", …}]}`; the last 64 signals, `n` rising, so that a window that reloads can take them again. Actions: `call/start {contact}`, `call/take`, `call/decline`, `call/end`, `call/signal {sdp|ice object}`, `call/media {mic,cam,screen,w?,h?}`.
3. `gd_call_bridge.c`: when the channel's route is `reach`: UDP socket on the first own LAN address, else 127.0.0.1; its address is appended to `signals` as an ICE candidate `candidate:lo 1 udp 1 <ip> <port> typ host`; datagrams go through a stream of `reach` with `0x81` and back to the last local sender. Datagrams over 1 400 bytes are dropped (WebRTC packets stay below 1 200).
4. Notification for `ringing_in`: "<name> is calling", buttons `Answer` and `Decline`; `Answer` takes the call and starts `ghostdesk-desktop` through the present `cli_desktop` way. Without `ghostdesk-desktop` installed or with the headless build `judge` answers `unavailable`.
5. A device that has no `call` (older) answers `unavailable` or `invalid`: `why` = `old`, shown as "Update the app on {name}'s device."
6. Events of the call go into the chat as one local line: record `kind` `call` `{"out","ms","why"}`, **not** sent to the other side, synced to own devices; shown as "Call · 3 min", "Missed call", "No answer". An older own device stores it as an unknown kind (C4).
7. Tests: two and three engines: ring, take on one device ends the other with `taken`; decline; timeout with a clock hook; busy; blocked; stranger; signals order and the 64 limit; bridge passes 1 000 datagrams over `reach` on loopback.

**Do not touch** — `gd_av*`, `tailrtc/`, `gd_walkie*`.

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -R '^test_(call|chat|chat_store|sync|reach|walkie)$'
```

Pass when: all pass. **Line cap** — each file under 350. **Context Sync** — `linux/CONTEXT.md`, `icm/_rules/11-stack-adapters.md` (hub actions).

## Slice 16 — Desktop: the call

Contracts: R9.

**Files and symbols** — `desktop/src/ui/call/{peer.ts,useCall.ts,CallPage.tsx,CallBar.tsx,Ringing.tsx,call.css}` (create), `desktop/src/main/{window,calls,main}.ts`, `desktop/src/shared/api.ts`, `desktop/src/ui/chat/{Thread.tsx,Bubble.tsx}`, `desktop/src/ui/shell/Shell.tsx`, `desktop/src/ui/nav.ts`, `desktop/src/ui/parts/Icon.tsx` (edit), `desktop/src/ui/chat/TalkStrip.tsx` (delete), words, `desktop/test/{call.test.tsx,chat.test.tsx,shots-call.json}`, `.blocks/desktop-start.py` (its permission check), `icm/docs/ui-kit.md`.

**Edit instructions**

1. `peer.ts`: `class CallPeer` around `RTCPeerConnection`: three transceivers in the order of R9; `setCodecPreferences` H.264 then VP8; `replaceTrack` for microphone, camera, screen; `bundlePolicy: 'max-bundle'`; ICE servers only as given by the host (`call.ice`, empty while `internet` is off). Microphone: `getUserMedia({audio:{echoCancellation:true,noiseSuppression:true,autoGainControl:true}})`; camera 1280×720 at 30.
2. Permissions in `window.ts`: the request and check handlers allow only `media`, only for the origin `app://ghostdesk`, and only while `state.hub.services.call.state` is `open` or `ringing_out`; everything else stays refused. `setDisplayMediaRequestHandler` with `{useSystemPicker: true}` answers only in the same state; under Wayland the portal of the desktop asks. The CSP gets `media-src 'self' blob:`; `connect-src 'none'` stays (WebRTC is not covered by it).
3. `useCall`: takes new `signals` by `n`, offers when it is the caller after `take`, sends its own through `callSignal`; ends the peer when the state leaves `open`. The window may be hidden, not closed: closing it during a call asks "End the call with {name}?".
4. `Thread.tsx`: in place of the `radio` button `IconButton` `call`, label "Call {name}", disabled with the note "{name} cannot be reached now." when offline. Remove `TalkDialog`, `TalkStrip`, `walkieDirect` and the item `desk.talkLive`; the menu gets "Calls from {name}" with `Choice` "Ring" | "Off" (value `on` or `ask` → Ring, saved as `ask`; `off`).
5. `CallPage` (a place `call` in `nav.ts`): `PageHead` with `Avatar`, name and time; the other's screen, else camera, fills the body on canvas colour, `object-fit: contain`; without pictures the large `Avatar`; own camera 160 px in the lower right corner; bottom bar of `IconButton`s: microphone, camera, screen, and `Button` `danger` "End call". `CallBar`: the `.linkBar` "In a call with {name} · 03:12" with `Back to the call` on other pages.
6. `Ringing`: uses the frame of `Requests`: "{name} is calling", `Decline`, `Answer`. Outgoing: `CallPage` with "Ringing…". The ring tone is made with Web Audio (two tones, 1 s on, 2 s off), silent when the system asks for no sound.
7. What ends a call is said by `say()`: "{name} did not answer.", "{name} declined.", "{name} is in another call.", "No direct way to {name}. A computer in node mode would help.", "The connection was lost.".
8. Tests with a fake `RTCPeerConnection`: order of signals, camera on and off without a new offer, mute, end, the permission rule as a pure function `mayUseMedia(origin, permission, callState)`.

**UI** — Sibling: `desktop/src/ui/screen/Picture.tsx` (picture on the page) and `chat/Thread.tsx` · Recipe: Detail · Components: `PageHead`, `Avatar`, `IconButton`, `Button`, `.linkBar`, `Requests` frame. New icons `call`, `callEnd`, `micOff`, `camera`, `cameraOff`, `screenShare`. New component `CallBar` in the kit (replaces `TalkLine`); the row "Live talk" leaves the kit.

**Do not touch** — `web/`, `main/host.ts`.

**Verification**

```bash
(cd desktop && bun run types && bun test && bun run build)
python3 .blocks/desktop-start.py --out dist/shots/start.png
python3 .blocks/desktop-shots.py --out dist/shots/call --steps desktop/test/shots-call.json --sizes 1180x760,420x640
```

Pass when: 0 failures; both blocks report `"ok": true`; pictures looked at. **Line cap** — each file under 250. **Context Sync** — `desktop/CONTEXT.md`, `icm/docs/ui-kit.md`, `icm/_rules/05-security-and-secrets.md` (one line: when the window may use microphone, camera and screen).

## Slice 17 — Android: the call

Contracts: R9 (without screen and control).

**Files and symbols** — `android/gradle/libs.versions.toml`, `android/app/build.gradle.kts` (`io.github.webrtc-sdk:android` 150.7871.10), `android/app/proguard-rules.pro` (`-keep class org.webrtc.** { *; }`), `AndroidManifest.xml` (`CallForegroundService`, types `microphone|camera|mediaProjection`; `USE_FULL_SCREEN_INTENT`), `A/call/{CallService,CallPeer,CallBridge,CallForegroundService,CallHub}.kt`, `A/ui/call/{CallScreen,CallParts,RingScreen}.kt` (create), `A/ui/chat/{ChatScreen,ConversationView,ChatBubble}.kt`, `A/nearby/NearbyHub.kt`, `A/{AppNav,AppRoutes}.kt` (edit), `A/ui/chat/TalkStrip.kt` (delete), `AT/CallTest.kt` (create), `android/app/src/androidTest/java/com/ghostdesk/android/ChatScreensTest.kt` (edit), `icm/docs/ui-kit.md`.

**Edit instructions**

1. `CallService : NearbyServiceHandler` mirrors Slice 15 steps 1, 3, 5 and 6; `CallState` as a `StateFlow`. `CallPeer` mirrors Slice 16 step 1 with `PeerConnectionFactory`, `JavaAudioDeviceModule` (hardware echo canceller and noise suppressor on when present), `DefaultVideoEncoderFactory`, `Camera2Enumerator` (front first, `Switch camera`).
2. `AudioManager` mode `MODE_IN_COMMUNICATION` during a call, speaker when a picture is shown, else earpiece, `setCommunicationDevice` from Android 12 on; the old mode comes back at the end. The walkie-talkie and a voice recording stop when a call opens.
3. Ringing in: a notification of the new channel `calls` (importance high, `CallStyle.forIncomingCall` from Android 12 on) with a full-screen intent to `RingScreen`; without the permission it stays a heads-up notification. `Answer` checks `RECORD_AUDIO` first; refused: the call opens muted with "The microphone is not allowed."
4. `CallForegroundService` runs with type `microphone`, adds `camera` while the camera is on. It starts only from `Answer`, `Call`, or the visible screen, as Android demands for these types.
5. `CallScreen` as `CallPage` of Slice 16 step 5 with `SurfaceViewRenderer`; proximity sensor turns the display off while the earpiece is used. In a chat: `Icons.Outlined.Call`, "Call <name>", in place of `Talk live`; the menu entry "Calls from <name>" with `Ring`, `Off`. The conversation shows a bar "In a call with <name>" on other pages. Words as in Slice 16.
6. Tests: state machine with fake channels (the cases of Slice 15 step 7), `candidateOf(ip, port)`, words for each `why`.

**UI** — Sibling: `A/ui/screen/PictureScreen.kt`, `A/ui/chat/ConversationView.kt` · Recipe: Detail · Components: `PageBar`, `Avatar`, `IconButton`, `Button`, `AlertDialog`. The row "Live talk" leaves the kit. On a TV a call has no camera button and no ringing screen.

**Do not touch** — `walkie/` other than calling its public `leave()`, `av/`.

**Verification**

```bash
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug :app:minifyReleaseWithR8 && ls -l app/build/outputs/apk/debug/app-debug.apk
```

Pass when: `BUILD SUCCESSFUL`, `CallTest` 0 failures; the size of the APK before and after is noted in `changes.md` (more than +45 MB: stop and ask). **Line cap** — each file under 350. **Context Sync** — `android/CONTEXT.md`, `icm/_rules/11-stack-adapters.md` (library version).

## Slice 18 — Pointing on a shared screen

Contracts: R9 (kind `0x16`).

**Files and symbols** — `linux/src/services/{gd_remote_wire.{c,h},gd_remote.c}`, `linux/src/input/tr_uinput_remote.{c,h}` (`tr_uinput_remote_point`), `A/remote/{RemoteWire,RemoteTarget,RemoteAccessibilityService}.kt` (`point`), `desktop/src/shared/hub/remote-wire.js` (`pointPacket`), `tests/fixtures/remote-point.json` (create), `linux/tests/test_remote_wire.c`, `AT/{RemoteWireTest,RemoteTargetTest}.kt`, `tests/hub-remote.test.mjs`, `icm/docs/nearby-services.md` (C5).

**Edit instructions**

1. Wire: kind `0x16`, 5 bytes as R9; another length or phase is INVALID. Phase 1 and 2 are not droppable. Held: released 1 s after the last packet with phase 0 or 1; senders repeat every 250 ms.
2. Linux: a second uinput device "GhostDesk Pointer" with `ABS_X`, `ABS_Y` 0–65535, `BTN_LEFT` and `INPUT_PROP_DIRECT` not set, so that it acts as an absolute mouse; made at the first point. With several displays the part is of the **shared** one: `gd_remote_area(x, y, w, h, total_w, total_h)` maps it; Slice 19 sets it.
3. Android: phase 1 begins a stroke with `GestureDescription.StrokeDescription(path, 0, 50, willContinue = true)`, moves continue it with `continueStroke`, phase 2 ends it. A press of more than 500 ms without a move is a long press by itself. At most one stroke in flight; moves that come meanwhile are joined into the next path. `guarded()` for friends as today: no point reaches Lightsout's own windows. From Android 8 on, which is the app's least version.
4. `accept` args: `"point"`: Linux when uinput works, Android when the accessibility service runs.
5. One fixture of eight packets for all three languages.

**Do not touch** — the kinds that exist, permissions of `remote`.

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -R '^test_(remote_wire|bt_services)$'
node --experimental-default-type=module --test tests/hub-remote.test.mjs
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug
```

Pass when: 0 failures in each. **Line cap** — `gd_remote.c` at 412 gains at most 30 lines. **Context Sync** — C5 table.

## Slice 19 — Screen and control in calls

Contracts: R9 (all).

**Files and symbols** — `linux/src/services/{gd_call.c,gd_call_page.c,gd_remote.c}`, `linux/tests/test_call.c`; `desktop/src/ui/call/{CallPage.tsx,peer.ts,SharedScreen.tsx (create),AskScreen.tsx (create)}`, `desktop/src/ui/devices/{DevicePage.tsx,deviceModel.ts}`, `desktop/src/main/{window,calls}.ts`, words, `desktop/test/call.test.tsx`; `A/call/{CallService,CallPeer,CallForegroundService,CallCapture (create)}.kt`, `A/remote/RemoteTarget.kt`, `A/ui/call/{CallScreen,SharedScreen (create)}.kt`, `A/ui/hub/DeviceSheet.kt`, `AT/CallTest.kt`.

**Edit instructions**

1. `ask`, `say`, `stop` as R9 on both hosts. Actions `call/ask {what}`, `call/say {what, yes}`, `call/stop {what}`. A question that is not answered within 30 s counts as no. `control` without a shared screen first asks for the screen: one question, "<name> wants to see and control your screen."
2. Grant: `gd_call_controls(gd_services_t *, const char *device)`, asked by `judge` of `remote` before its own rule, and by its revocation every 250 ms; the same in `RemoteTarget.kt`. It is true only while `control` was allowed here, the screen is shared, and the call is open.
3. Desktop shares with `getDisplayMedia({video:{frameRate:30}, audio:false})`; the display's place goes to `gd_remote_area` when the source is a whole screen; for a single window `control` is refused with "Share the whole screen to let {name} control it.".
4. Android shares: `MediaProjectionManager.createScreenCaptureIntent()` from the visible screen or, when the app is behind, from the notification of the question; first `startForeground` with type `mediaProjection`, then `ScreenCapturerAndroid`, longest side at most 1280, 30 fps, new size after rotation (`media` with `w`, `h`). `onStop` (screen locked, or stopped by the owner): `media` `screen:false` and the line "Sharing ended." While it is shared, a notification has `Stop sharing`.
5. Viewer: `SharedScreen` turns pointer and touch into `0x16` over the contained picture (letter boxes ignored), wheel into `0x13`, keys into `0x14` and `0x15`; for a phone the buttons Back, Home, Recent below the picture (`0x10` 6, 7, 18). It opens the service `remote` with `{"use":"remote"}` once `say` `yes` came. A frame of 2 px in the accent token and the words "You control <name>'s screen" show that control is on; at the controlled side: "<name> controls this screen" with `Stop`.
6. Without the accessibility service a phone answers the question with a page that explains it: "To let <name> control this phone, turn on Lightsout under Accessibility.", `Open settings`; on Android 13 and newer also the line "If it is greyed out: App info → ⋮ → Allow restricted settings."
7. Own devices (mode `screen`): `DevicePage` and `DeviceSheet` get the tile "See and control" for phones and "See live" for computers without a grant; it opens the call page without microphone and camera buttons. The asked own computer shares through its saved portal permission when its desktop app runs, else answers `unavailable`; the present `Control` tile (viewer) stays for computers. An own phone shows a notification "Your computer <name> wants to see this phone" → Android's question.
8. In the menu of a call: "Share my screen", "Ask to see <name>'s screen", "Ask to control <name>'s screen".
9. Tests: no grant without a yes; the grant ends with `stop`, end of sharing and end of call within 1 s; a third device gets none; letter box mapping as a pure function with fixtures for portrait and landscape.

**UI** — Sibling: `desktop/src/ui/screen/Picture.tsx`, `A/ui/screen/PictureScreen.kt` · Recipe: Detail, Dialog · Components: `Menu`, `Dialog`, `IconButton`, `AlertDialog` through `PromptDialog`.

**Do not touch** — `POST /api/session/unlock`, `tr_host_*`, the viewer in `web/`.

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -R '^test_(call|remote_wire|bt_services)$'
(cd desktop && bun run types && bun test && bun run build)
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug
```

Pass when: 0 failures in each. This slice changes three source roots because one permission rule must agree in all; when it proves too large, stop after step 2 with green tests and tell the owner. **Line cap** — new files under 250. **Context Sync** — `icm/docs/nearby-services.md` C2 (row `remote`: "or allowed in a call"), the three `CONTEXT.md`.

---

# Part D — node and Internet

## Slice 20 — Linux: node store and service

Contracts: R7, R3 (passing on).

**Files and symbols** — `linux/src/services/{gd_node.c,gd_node_store.c,gd_node_log.c,gd_node_peers.c,gd_node_page.c,gd_node.h,gd_node_internal.h}` (create), `gd_services.c` (edit: weak `gd_node_new`, `gd_node_serve`), `linux/src/cli_commands.c`, `linux/src/cli_node.c` (create: `ghostdesk node on|off|status|log`), `linux/tests/test_node.c` (create).

**Edit instructions**

1. `gd_node_store.c`: files of R7; `put` writes `jobs/<J>.new`, `fsync`, `rename`; at the start damaged or expired files go away. J is checked as 64 lower-case hex before it becomes a file name. Functions: `gd_node_store_open/close/put/get/drop/list/done_add/done_has`, limits per giver as R7 (`giver` = person id, else device id, kept in the head).
2. `gd_node.c`: the service; judge lets in while `who` is not `nobody`; a computer whose switch is off still **receives** jobs meant for itself (hook `gd_node_receive_fn`, used in Slice 21) and `done`, but answers `put` for others with `no`, `off`. Signature check of `D` with the P-256 point whose device id is that of `by`.
3. `gd_node_peers.c`: nodes in reach = devices whose `reach` channel said `node`, or that answered `node:true`; `have` after opening and at each change; only what the other lacks is sent; a `claim` stops own delivery of that job for 30 s. Registry as R7, given to `tr_reach` for its `list`.
4. The switch also calls `tr_reach_set_node(n, on)`.
5. Log as R7; `gd_node_log(ev, …)`; every ending of a job is logged once. Rotation at 512 KiB.
6. Hub: state `services.node` `{"on","limit","used","jobs","mine","done","nodes":[{"id","name","online"}],"log":[last 100 lines]}`; actions `node/set {on?,limit?}`, `node/clear` (drops strangers' jobs only), `node/log {before?}`.
7. CLI: `ghostdesk node status` prints on or off, used of limit, waiting jobs, nodes in reach; `log` prints the lines with local time.
8. Tests: three nodes on loopback: a job given to A is on B and C after `have`; delivered once by B; A and C drop it on `done`; a forged `done` is ignored; full store: stranger's job goes, friend's stays; 20-job limit of strangers; restart keeps all; a job id with `../` is refused; two nodes that see the receiver at the same moment: the receiver counts two `put`s and shows one (receiver hook).

**Do not touch** — `gd_sync*`, `gd_chat*` (Slice 21).

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -R '^test_(node|reach|host_hub)$'
```

Pass when: all pass. **Line cap** — each file under 350. **Context Sync** — `linux/CONTEXT.md`, `icm/_rules/11-stack-adapters.md` (folder, CLI, hub actions).

## Slice 21 — Messages through nodes, both

Contracts: R7 (sealed job), R8.

**Files and symbols** — `linux/src/services/{gd_mail.c,gd_mail.h}` (create: `gd_mail_job_id`, `gd_mail_seal`, `gd_mail_open`), `linux/src/services/gd_chat_mail.c` (create: when and what), `gd_chat_deliver.c`, `gd_chat_internal.h` (edit: hooks), `linux/src/nearby/tr_person.{c,h}` (edit: `tr_person_sign`, `tr_person_open_ecdh` for the present and earlier keys), `A/chat/{ChatMail,ChatMailSeal}.kt`, `A/nearby/NodeService.kt` (create), `A/chat/{ChatService,ChatDelivery}.kt`, `A/nearby/{Person,NearbyHub}.kt` (edit), `tests/fixtures/mail.json`, `.blocks/mail-vectors.py` (create), `linux/tests/test_mail.c`, `AT/MailTest.kt`, `.blocks/{reach-e2e.py,INDEX.md}` (edit).

**Edit instructions**

1. Seal and open as R7, on Linux with OpenSSL EVP, on Android with `KeyAgreement("ECDH")`, `Mac`, `Cipher("AES/GCM/NoPadding")`. `mail-vectors.py` makes the fixture with Python's `cryptography` from fixed test keys, independently of both.
2. An earlier person key is kept after a move for 14 days **on the device that moved** (`person.json` `"old":[{"key","secret","at"}]`, 0600), so that a job sealed for it still opens. It is wiped when the reason of the move was the removal of an own device.
3. `gd_chat_mail.c` follows R8 with a clock given by the caller; `gone` or blocked contacts and contacts without a card never go to nodes; reactions, deletions and `ask` go as messages of C4; large files (offers) go as the offer only.
4. Receiving: `gd_node_receive` → `gd_mail_open` → checks: card valid, `sig` right, J equals the computed one, `msg` parses → the same function that takes a channel's `msg`, with the media written first. Then `done`. When it does not open: no `done`, `{"t":"no","why":"limit"}`, so that a node cannot be made to forget by a broken copy.
5. Android `NodeService`: a phone is never a node; it gives jobs to nodes and receives its own.
6. Marks: one tick = kept by an own computer **or** a node; the message's sheet says "Waiting on a node".
7. `reach-e2e.py` gets the stories `node-mail` (A writes, A goes off, node N keeps, B comes, message once, `delivered` when A returns), `two-nodes` (N1 and N2 both hold it; B gets it once; both are empty within 30 s) and `node-pass` (A and B in two networks that cannot reach each other, N in both: chat and a 2 MiB file).

**Do not touch** — C4 wire, `gd_sync` records.

**Verification**

```bash
python3 .blocks/mail-vectors.py
cmake --build linux/build-full && cmake --build linux/build-hooks && ctest --test-dir linux/build-full --output-on-failure -j4 -R '^test_(mail|node|chat|chat_store|sync|person)'
python3 .blocks/reach-e2e.py --bin linux/build-hooks/ghostdesk-cli
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug
```

Pass when: 0 failures, both blocks `"ok": true` with seven stories. **Line cap** — `gd_chat_deliver.c` gains at most 20 lines; `tr_person.c` is at 490: move the file reading to `tr_person_file.c` first. **Context Sync** — `icm/docs/features.md` later (Slice 27), `linux/CONTEXT.md`, `android/CONTEXT.md`.

## Slice 22 — Desktop: node settings and log

Contracts: R7 (state of Slice 20 step 6).

**Files and symbols** — `desktop/src/ui/settings/{Node.tsx,NodeLog.tsx}` (create), `Settings.tsx`, `desktop/src/shared/api.ts`, `desktop/src/main/calls.ts` (`nodeSet`, `nodeClear`, `nodeLog`), `desktop/src/ui/parts/Icon.tsx` (`node`), words, `desktop/test/settings.test.tsx`, `desktop/test/sample-state.json`.

**Edit instructions**

1. Page `node`, title "Node", list text "On · 3 messages waiting" or "Off". `Card` "This computer as a node": `SwitchRow` "Use this computer as a node", text "It keeps messages for people nearby who are away, and connects devices that cannot reach each other. It cannot read them. It works with this window closed."
2. While on: `Card` "Storage": `Choice` "50 MB", "200 MB", "1 GB"; `<progress>` with "{used} of {limit} used"; `Button` "Delete strangers' messages" with a `Dialog`. `Card` "Other nodes": one `Row` each, or the text "No other node in reach.".
3. `Card` "Log": the last 20 lines as `Row`s without icon: words by `ev` ("Keeping a message for {code}", "Delivered to {code}", "Done elsewhere", "Expired", "Refused: {why}", "Node {name} connected", "Node {name} lost", "Passing a connection on for {code}"), time at the end; device names where known; `Button` "Show all" opens `NodeLog`, a `Sheet` with "Copy" in `foot`, older lines on scrolling. Empty: "Nothing happened yet."
4. Startup hint: when the host does not start at login, a `Row` "This computer starts Lightsout by hand" → page `startup`.

**UI** — Sibling: `desktop/src/ui/settings/Privacy.tsx` · Recipe: Settings · Components: `Card`, `SwitchRow`, `Choice`, `Row`, `Button`, `Dialog`, `Sheet`, `.progress`.

**Verification**

```bash
(cd desktop && bun run types && bun test && bun run build)
python3 .blocks/desktop-shots.py --out dist/shots/node --sizes 1180x760,420x640
```

Pass when: 0 failures; no error, overflow or small target. **Do not touch** — `linux/`. **Line cap** — each file under 160. **Context Sync** — `desktop/CONTEXT.md`.

## Slice 23 — Shared: DHT, stream, Nostr events

Contracts: R6.

**Files and symbols** — `shared/reach/{lo_bencode.c,lo_dht.c,lo_dht_nodes.c,lo_stun.c,lo_meet.c,lo_stream.c,lo_nostr.c,lo_record.c,lo_reach.h}`, `linux/tests/{test_reach_dht,test_reach_stream,test_reach_nostr}.c`, `.blocks/{net-fakes.py,relay-check.py,dht-check.py,INDEX.md}` (create / edit), `tests/fixtures/nostr-events.json`.

**Edit instructions**

1. All of it is one object `lo_net_t` without threads: the caller gives one UDP socket, a clock and random bytes, calls `lo_net_input(packet, from)`, `lo_net_tick(now_ms)` → next time, and gets results by callbacks. So the tests need no real time, and Linux and Android use the same code.
2. `lo_bencode.c`: reader with a depth limit of 8 and no allocation; writer into a buffer. Every length from the network is checked before use.
3. `lo_dht.c`: `get_peers` is not needed; `ping`, `find_node`, `get`, `put` (BEP 44, mutable, with `salt`, `seq`, `sig`). Lookup: 8 in parallel, 1.5 s each, ends when the 8 nearest have answered or after 12 s. Answers are taken only for the right transaction id and address; private addresses in `nodes` are ignored. The highest valid `seq` wins. Token bucket: 40 packets a second.
4. `lo_record.c`: endpoint record, knock and `here` as in R6: build, seal, open, check. The device signature is made by a callback of the caller, because the key lives in OpenSSL or Android.
5. `lo_nostr.c`: event id (SHA-256 of the canonical array), Schnorr signature with libsecp256k1, check of incoming events, building of `EVENT`, `REQ`, `CLOSE`, reading `EVENT`, `OK`, `EOSE`, `NOTICE`. No sockets here. Fixture: three events made by an independent Python block part with the test vectors of BIP-340.
6. `relay-check.py` (**talks to the real relays; run once by hand in this slice**): with throw-away keys and random content it sends one event of kind 20445 and one of 4455 with 48 KiB and an expiration to each relay of R6, reads them back, and prints for each `{"relay","ephemeral":bool,"stored":bool,"why"}`. Fewer than three relays that do both: **stop and ask the owner**; propose the three other relays of findings F11 or a smaller limit. The result goes into `findings.md`.
7. `dht-check.py` (real DHT, by hand): puts and gets one random record through the C code (`test_reach_dht --live`), as findings F7.
8. `lo_meet.c` and `lo_stream.c`: meeting and KCP as R6; `lo_stream_send/recv/want_write`, end after 30 s without a packet, keep-alive every 15 s.
9. `net-fakes.py`: a small DHT of 20 nodes, a STUN server and two relays on loopback, for the tests of Slices 24 to 26; it can lose packets (`--loss 5`) and imitate a NAT that gives each target another port (`--symmetric`).
10. Tests: hostile bencode (too long, too deep, cut), wrong signature, old `seq`, replayed knock, stream of 8 MiB with 5 % loss arrives whole within 60 s of simulated time.

**Do not touch** — `linux/src`, `android/`.

**Verification**

```bash
cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -R '^test_reach_'
python3 .blocks/relay-check.py
```

Pass when: ctest 0 failures; at least three relays with both `true`. **Line cap** — each file under 420. **Context Sync** — `shared/CONTEXT.md`.

## Slice 24 — Linux: reached over the Internet

Contracts: R6, R8 step 3, R3 (c).

**Files and symbols** — `linux/src/net/{gd_net.c,gd_net_ws.c,gd_net_people.c,gd_net.h}` (create), `linux/src/nearby/{tr_reach.c,tr_nearby_tls.c}` (edit: a link from a given stream), `linux/src/services/{gd_services.c,gd_chat_mail.c,gd_call_page.c}` (edit), `linux/src/cli_net.c` (create: `ghostdesk internet on|off|status`, `ghostdesk nearby find <username> <code>`), `linux/tests/test_net.c` (create), `.blocks/net-e2e.py` (create).

**Edit instructions**

1. `gd_net.c`: one thread with the UDP socket (port 7445 when free, else any) and `lo_net_t`; on only while `internet` is on in `settings.json` (default off). Turning it off closes everything within 1 s and publishes nothing more.
2. `gd_net_ws.c`: WebSocket client (RFC 6455, text, masking, ping, fragments up to 128 KiB) over OpenSSL with certificate and host name checks; reconnect 5 s doubling to 10 min; four of the relays of the setting `internetRelays`.
3. `gd_net_people.c`: whom to look for: friends (username and codes from their cards' devices, name of the entry), own devices, and searches by hand. A friend without any route is looked up at the start, on a network change and then every 15 min with a random shift; a knock only when there is something to do (message waiting, call, own request, `reach` wanted by a node). Never more than 6 lookups at a time.
4. A stream becomes one end of a socketpair as in Slice 4 step 5; the knocking side runs the TLS client on it and opens `reach` (R3 c). The device then has the route `reach` with `via` "".
5. Our own nodes in the record: up to two nodes with an open `reach` channel here.
6. Nostr mail: R8 step 3 through `gd_net_mail(J, bytes)`; receiving gives the bytes to `gd_node_receive`; `done` goes back as a kind 4455 event to the writer's devices when no channel is there.
7. Calls: a `call/start` to a contact that is out of reach with `internet` on: knock, "Looking for {name}…", then as usual; after 15 s `why` = `noway`. `call.ice` in the state has the two STUN addresses while it is on.
8. State `services.net`: `{"on","state":"off"|"starting"|"ready"|"offline","relays":int,"dht":bool,"nat":"open"|"steady"|"changing","relayList":[…]}`; actions `net/set {on?, relays?}`, `net/find {user, code}` → `{"found":{"id","name","user"}}` or 404 "Nobody was found under this name and code. They must have \"Reach me over the internet\" on.".
9. Log lines without addresses, names or codes.
10. Tests and `net-e2e.py` (with `net-fakes.py`, in namespaces of `reach_net.py`): two hosts behind two NATs find each other, friend request, chat, file of 2 MiB; with `--symmetric` on both sides: only messages, through the relay, once, and a call says `noway`; with a node in between: all of it; off: no packet leaves (counted by `nft`).

**Do not touch** — `tailrtc/`, Tailscale code.

**Verification**

```bash
cmake --build linux/build-full && cmake --build linux/build-hooks && ctest --test-dir linux/build-full --output-on-failure -j4 -R '^test_(net|reach|node|mail|call|chat)'
python3 .blocks/net-e2e.py --bin linux/build-hooks/ghostdesk-cli
```

Pass when: 0 failures and `"ok": true`. **Line cap** — each file under 420. `net/` may import `nearby/`, `shared/`, `util/`; `services/` may import `net/`. **Context Sync** — `linux/CONTEXT.md`, `icm/_rules/11-stack-adapters.md` (layers, ports, hosts), `icm/_rules/05-security-and-secrets.md` (what leaves the device with `internet` on).

## Slice 25 — Android: reached over the Internet

Contracts: R6, R8 step 3.

**Files and symbols** — `android/app/src/main/cpp/lo_jni_net.c` (create), `A/reach/{NetHub,NetSocket,RelayClient,NetPeople}.kt` (create), `A/reach/{ReachNative,ReachService}.kt`, `A/chat/ChatMail.kt`, `A/call/CallService.kt`, `A/data/Models.kt` (`internet: Boolean = false`, `internetRelays: List<String> = emptyList()`), `A/nearby/{NearbyHub,NearbyService}.kt` (edit), `AT/NetTest.kt` (create).

**Edit instructions**

1. JNI: `lo_net_t` as a handle; one Kotlin thread owns it, a `DatagramSocket` bound to the current default network (`Network.bindSocket`), new after each change of it.
2. `RelayClient`: WebSocket over `SSLSocket` with `HttpsURLConnection.getDefaultHostnameVerifier()`; the frames of Slice 24 step 2; ping every 4 min on Wi-Fi, 9 min on mobile data.
3. Battery and data: with the app closed only two relay connections, no DHT but the publishing every 45 min on Wi-Fi; on mobile data in the background nothing but the relays. In the foreground as Linux, with `NetPeople` as Slice 24 step 3.
4. A knock while the phone sleeps: a partial wake lock of at most 20 s.
5. Streams, `reach`, mail, calls as Slice 24 steps 4, 6, 7.
6. Interop: `NearbyInteropTest` gets the case "internet" against `ghostdesk-cli` and `net-fakes.py`, run by `net-e2e.py --android`.
7. Tests: WebSocket frames, battery rules as a pure function `netPlan(foreground, wifi, metered, on)`.

**Do not touch** — screens (Slice 26).

**Verification**

```bash
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug :app:minifyReleaseWithR8; cd ..
JAVA_HOME=/home/faycal/Android/jdk python3 .blocks/net-e2e.py --bin linux/build-hooks/ghostdesk-cli --android
```

Pass when: `BUILD SUCCESSFUL` and `"ok": true`. **Line cap** — each file under 350. **Context Sync** — `android/CONTEXT.md`.

## Slice 26 — Add by username, both apps

Contracts: R6 (switch, search), R4.

**Files and symbols** — `desktop/src/ui/settings/Internet.tsx`, `desktop/src/ui/devices/FindPerson.tsx` (create), `Settings.tsx`, `DeviceList.tsx`, `calls.ts`, `api.ts`, words, `desktop/test/settings.test.tsx`; `A/ui/hub/FindPersonSheet.kt` (create), `A/ui/hub/{HubScreen,HubViewModel}.kt`, `A/ui/settings/SettingsPages.kt`, `AT/HubDevicesTest.kt`.

**Edit instructions**

1. Settings page `internet`, title "Over the internet": `SwitchRow` "Reach me over the internet", text "People who know your username and device code can find this device. They can then learn its internet address. No account and no server of ours is used."; below while on: a `Row` "Ready", "Connecting…", or "No connection"; `Row` with username and code and `Copy`; under "More": the relays, one per line, `Save`, `Use the usual ones`. A relay must be `wss://host[:port]` (else "This is not a relay address."). Without an account: "Set a username and passkey first."
2. Add menu of both lists: "Add by username". Dialog or `AppSheet`: fields "Username" and "Device code" (accepts with or without dashes, 16 hex digits, shows them in groups of four), button `Find`; states: searching "Looking for {name}…" with a progress sign after 300 ms, at most 20 s; found: name, code, `Add as a friend`; not found: the sentence of Slice 24 step 8; switch off: "Turn on \"Reach me over the internet\" first." with `Turn on`.
3. A person found and asked stands under `Friends` with "Asked · waits for an answer" until answered (R4 `asks`).
4. Same strings in both apps.

**UI** — Siblings: `desktop/src/ui/settings/DirectLink.tsx`, `AccountDialog.tsx`; `A/ui/hub/AddEditMachineDialog.kt`, `DeviceSheet.kt` · Recipes: Settings, Dialog, Sheet · Components: `Card`, `SwitchRow`, `Row`, `Dialog`, `.field`; `AppSheet`, `SettingSwitchRow`, `Button`.

**Do not touch** — protocol code.

**Verification**

```bash
(cd desktop && bun run types && bun test && bun run build)
python3 .blocks/desktop-shots.py --out dist/shots/internet --sizes 1180x760,420x640
cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleDebug
```

Pass when: 0 failures in each, no overflow or small target. **Line cap** — each file under 200. **Context Sync** — `desktop/CONTEXT.md`, `android/CONTEXT.md`.

## Slice 27 — Docs, site, full checks

**Files and symbols** — `icm/docs/features.md` (new: Calls, Node, Over the Internet, QR Pairing; changed: Nearby Devices, Friends, Chat, Remote Control, Walkie-Talkie; removed: Talk Live), `icm/docs/{history,roadmap-todos}.md` (TODO 1 closed), `icm/docs/site-coverage.json`, `README.md` (firewall: TCP and UDP 7445, UDP 5353; calls; node; Internet), `site/index.html` with an `id="next"` block, `tests/site.test.mjs` if it counts features, every touched `CONTEXT.md`.

**Edit instructions**

1. Each feature by the form of `icm/_rules/12-feature-catalog.md`, `Tested:` only with what was run. Plain words on privacy as in the spec.
2. The site: calls with camera and screen, node, Internet without a server of ours, QR; no claim that relays or the DHT hide who talks to whom.
3. Run every command of `icm/_rules/11-stack-adapters.md` for Linux, JS, web smoke, desktop, Android, plus `reach-e2e`, `net-e2e`, `nearby-e2e` plain, `--chat`, `--android`. Independent ones side by side.
4. Hand test of the spec's acceptance with the owner's Pixel 5 and OnePlus 8T: list what the owner must do, do the rest over `adb` and the CLI, and write each result into `verify.md`. A test that could not be done is named, never counted as passed.

**Verification**

```bash
python3 -I icm/_tools/links.py
python3 -I icm/_tools/check_caps.py
python3 -I icm/_tools/check_icm.py
ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'
node --experimental-default-type=module --test tests/*.test.mjs
```

Pass when: 0 broken, 0 violations, 0 failures. **Do not touch** — runtime code, but for a fault found here, which goes through `icm/_rules/02-auto-plan.md` §5. **Line cap** — `CONTEXT.md` files under 80 lines. **Context Sync** — this slice is it. **Rollback** — `git checkout -- icm README.md site`.

## Final gated step (irreversible — fresh explicit approval required)

- [ ] Turn `id="next"` into the 3.1.0 release on `site/`, push to `main`, publish 3.1.0, watch CI, Release and Pages, update this computer (`ghostdesk update`, packages with the owner's password) and the phones.

## Risks

- **Size**: 27 slices in one release. Parts A to D are in an order that leaves a working program after each; the owner can still ask for a release after any part.
- **Relays may refuse our event kinds** (not tested): Slice 23 step 6 stops the run then.
- **Direct connections over the Internet** work for most, not all, pairs; a published measurement gives about 70 % for this step, mobile networks probably less. Not measured with the owner's mobile network until Slice 27.
- **Native code in the Android app** is new: NDK in CI, 16 KiB pages, larger APK (WebRTC in addition). A missing library must cost only these features.
- **A node for strangers** uses the owner's disk and line, bounded by R7, off by default.
- **Searching the outer network** is a port scan of at most 254 addresses on one port; on a company or campus network it may be noticed. It can be switched off (R2).
- **The app window may now use microphone, camera and screen**: only during a call (Slice 16 step 2), checked by a test.
- **Friends file version 2** cannot be read by 3.0.x; a copy of version 1 is kept.
- **Known fault that this run ends**: "Live talk: the question stays on the others", as live talk goes away. Still open: message order with different clocks; the 2.x double message.
