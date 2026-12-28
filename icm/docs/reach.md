# Reach and calls — protocol

Contracts of 3.1.0: finding devices on every network and over the Internet, friends as people, QR codes,
the node and calls. It extends [`nearby-services.md`](nearby-services.md). Code shared by Linux and Android:
`shared/reach` (`lo_reach.h`).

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
- Switch `nearbyOuter` in the settings file of a computer, on by default: "Look behind the router".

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
- **Nostr**: relays by default `relay.damus.io`, `nos.lol`, `relay.primal.net`, `nostr.mom`, `offchain.pub` over `wss`; four are kept open, the list is a setting. Events (NIP-01, Schnorr) are signed with a **new random key each**, content = base64 of the sealed bytes, tag `["p", x-only public key from the target's nostr secret]`. Kind `20445`: knock and `here` (not stored by relays). Kind `4455` with `["expiration", now + 7 days]` (NIP-40): a sealed job (R7) of at most 45 KiB (common relays refuse an event over 64 KiB); larger ones do not go this way.
- Subscription: `{"kinds":[20445],"#p":[own],"since":now-90}` and `{"kinds":[4455],"#p":[own],"since":last seen - 2 days}`. An event is checked (id, signature, size) before it is opened.
- **Switch** `internet`, off by default. Off: no DHT, STUN or relay traffic at all. A device never appears in a list because of R6 unless it is a friend, an own device, or was looked for by name.

### R6 on the wire (as built in `linux/src/net/`; Android does the same)

- A node names **itself** first in the `node` list of its endpoint record (`ep` empty), then up to two nodes with an open `reach` channel. Whoever is named is a node: a friend or own device that is one is knocked whenever there is no route to it.
- A kind `4455` content is `lo_seal` (target's `seal`) of `'J'` ‖ 64 hex digits of the job ‖ sealed job, or `'D'` ‖ one `D` object of R7. The sealed job is therefore at most 45 KiB − 106 bytes. `done` is sent back this way, to every device on the writer's card, when none of them is in reach.
- A knocking side sends the knock again every 4 s while no `here` came and no stream stands, and lists the device once `here` named it (after 6 s without one, under the username).
- A link over the Internet with a device that is neither own nor a friend's gets no `list` and is in none; its claims are not taken. One that such a device opened is not listed here until it becomes a friend.
- Both sides need an account: without one nothing is sent.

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
3. After 30 s still without a `kept`, or when no node is in reach, and `internet` is on and the sealed job is at most 45 KiB: Nostr, once for each message.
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

## R10 — The way to a device

`route` of a device in `GET /api/hub/state`: `lan`, `direct`, `tailnet`, `bluetooth`; for the route `reach`: `node` when `through` is not empty, else `internet` when its link was made by R6, else `router` (R2). `""` for a device not in reach. A window treats an unknown word as `""`. Nothing changes between devices.

## R11 — Screen and control outside a call (extends R9)

- Mode `screen` from OWN: as in R9. A phone that is locked answers `locked`.
- Mode `screen` from FRIEND, asked side a **phone**: let in with `{"ring":true}`; nothing is sent before its owner agreed. `take` comes after the owner's yes **and** Android's. A no is `{"t":"no"}`. 45 s without either: `timeout`. A computer still answers `unpaired`: it is asked through `nearby/connect`.
- STRANGER: `unpaired`. A blocked friend: `hidden`.
- A side older than 3.2 answers a friend with `unpaired`; the caller then says "Update Lightsout on {name}."

## R12 — The service `clip`

- `args` `{"v":1,"type":"text/plain"|"image/png"|"image/jpeg","size":int}`; `accept` args `{"v":1}`. Judge: OWN only, else `unpaired`; other type or `size` 0: `invalid`; text above 262 144 bytes or picture above 12 582 912: `limit`; a picture over Bluetooth: `limit`.
- Packets `0xA0` of 1 to 65 536 bytes (4096 over Bluetooth), then `{"t":"end"}` → `{"t":"set"}` or `{"t":"no","why":"invalid"|"unavailable"}`; then the asker closes with `ended`. More bytes than `size`: `invalid`. Text must be UTF-8 without NUL; a picture must begin with the magic bytes of its type. `quiet` 15 s. One at a time for each device, else `busy`. Content is never logged or stored in a file.

## R13 — The code that finds a person

- Text: `lightsout://me/` + base64url without padding. At most 271 characters in all.
- Bytes: `[version 1][16 id][4 made at, Unix seconds][1 n][n user][1 m][m name][1 e][e × 6: IPv4, port][1 k][k × 22: 16 id of a node, IPv4, port][4 CRC-32 (IEEE) of all before]`. `n` 0 to 64, `m` 0 to 63, `e` 0 to 6, `k` 0 to 2; address `0.0.0.0:0`: not known.
- Addresses in this order: own networks, Tailscale, the public one of R6. Too long: shorten the name at a character border to 16 bytes, then drop nodes, then addresses from the end, then the name.
- A reader refuses another version, a wrong length or CRC, control characters, and addresses that are loopback, multicast, broadcast or `0.0.0.0` with a port.
- It holds no secret and gives nothing: it leads to an ordinary friend request (R4). It is not signed; every connection requires that the TLS key has this `id`.
- **Finding**: (1) the id is listed → found. (2) A `hello` to each private or Tailscale address, 3 s. (3) With `internet` on and a user: the search of R6 for user and first 16 digits of the id, with the public address and nodes of the code as its first endpoint record, 18 s in all. Found only when the id proved itself.

## R14 — The service `face`

- Picture: JPEG, 256 × 256, at most 49 152 bytes, no metadata. `sha`: SHA-256, 64 lower-case hex.
- Head `H` = `{"person":id,"sha":hex|"","at":s,"key":130 hex,"sig":hex}`; `sig` by the person key over `lightsout-face-v1\n` + person + `\n` + at + `\n` + sha. `sha` `""`: removed. The larger `at` wins; one more than 600 s ahead of the clock is refused.
- `args` `{"v":1,"head":H|null,"have":hex|""}`; `accept` args the same of the asked side. Judge: OWN, FRIEND, and an accepted contact; else `unpaired`; blocked: `hidden`. Not over Bluetooth (`limit`).
- After opening, each side whose picture the other lacks (`have` differs from its `sha`) sends it in packets `0xA8` of at most 65 536 bytes, then `{"t":"end"}`. The opener closes with `ended` once both ends came, or at once when nothing is missing.
- A head is taken only when `sig` is right and `key` has the id `person`, and that is the person of the device's card. From OWN also one's own head. Opened to each own device and friend in reach: after a change, when it appears and was not asked for 24 h.

## R15 — The control link

- Link: `https://faycalrafa.github.io/ghostdesk/r/#1` + 64 hex digits (32 random bytes, `S`). The part after `#` never leaves the browser. One link at a time; it works for 10 min until a browser was let in, then until the session ends or `Stop`.
- Keys, both sides: `K(c)` = the find keys of R6 with user `S` (the 64 digits) and code `c`; `c` = `0000000000000001` for the phone, `0000000000000002` for the page. Of each only `nostr` (receiver's key) is used. `E` = HMAC-SHA-256(`F` of the phone's `K`, `link`): AES-256-GCM key.
- Message: event kind `20445` with `p` = the receiver's x-only key, signed with a fresh key; content = base64 of `[12 random][ciphertext and 16-byte tag]`, additional data `phone` or `page` (who sends). Plain: JSON with `"s"` (16 hex, chosen by the page for each visit), `"n"` (from 1, each used once) and `"at"` (Unix seconds; older than 90 s: dropped).
- Relays: the first four of the usual list, on both sides. A phone with an own relay list uses the usual ones for the link.
- `{"t":"hello","name":≤ 40 characters}` from the page, every 4 s until answered → `{"t":"wait"}`, then `{"t":"no","why":"declined"|"busy"|"ended"|"timeout"}` or `{"t":"sdp","type":"offer","sdp"}` → `{"t":"sdp","type":"answer","sdp"}`; `{"t":"ice","c","mid","line"}` both ways, `{"t":"bye"}`.
- WebRTC, the phone offers: one video line `sendonly` (H.264 constrained baseline, then VP8) and the data channel `control`, ordered. STUN servers of R6. No sound.
- On `control`, binary, page → phone: `[kind][payload]` with the kinds `0x10`, `0x13`, `0x14`, `0x15`, `0x16` of C5. Phone → page: JSON `{"t":"size","w","h"}`, `{"t":"need","what":"accessibility"}`, `{"t":"locked","on":bool}`.
- The browser counts as a **friend** for every rule of C5: nothing on a locked phone, nothing in Lightsout's own windows.
