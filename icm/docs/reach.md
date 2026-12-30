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
- **No meeting within 12 s**: when one of them names a node both reach, `reach` through that node (R3). Else only messages (R8). Since 3.5 the relay of R24 comes before this.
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
  - Between nodes: `{"t":"have","jobs":[{"job","to","till","size"}],"done":[D]}`, in parts of at most 200; `{"t":"get","job"}` → `put`; `{"t":"claim","job"}`: "I am delivering this for 30 s", others wait; `{"t":"reg","list":[{"id","name","user","type","at":s,"ep":["ip:port"]}]}`, at most 128: devices with `who` = `everyone` seen in the last 10 min. Since 3.3 a node answers `have` only with what is done: jobs are not copied between nodes, `get` is ignored, and a job is on at most 3 nodes.
- **Registry**: a node keeps what other nodes sent (`reg`) for 10 min, at most 512, and never passes on an entry that it did not see itself (one step only).
- **Delivery**: when a device of `to` appears, the node claims the job, sends `put` to it, gets `done`, deletes the job, tells the other nodes and keeps `D` for 14 days (at most 10 000).
- **Limits**: storage 200 MiB by default (50, 200, 1000), 48 hours for each job, counted when it is first given. From one writer 5 MiB; from one stranger also 20 jobs, from anybody else 200. Full: the oldest strangers' jobs go first; an own or friend's job never gives way to a stranger's.
- **Files**: `~/.config/ghostdesk/node/` (0700): `node.json` (switch, limit), `jobs/<J>` (0600: one line of JSON head, then the sealed bytes), `done.json`, `node.log`, `node.log.1` (512 KiB each).
- **Log line**: `{"at":ms,"ev":"on"|"off"|"kept"|"delivered"|"done"|"expired"|"refused"|"node"|"lost"|"passing","job":first 8 digits?,"device":code?,"why"?,"size"?}`. Never a name, text or address.

## R8 — Which way a message goes

1. As today to each device of the contact in reach (any route).
2. After 10 s still `waiting`: the job goes to the nodes in reach, at most 3: own, then friends', then others. The state stays `waiting`, with `held` as for an own computer (one tick).
3. After 30 s still without a `kept`, or when no node is in reach, and `internet` is on and the sealed job is at most 45 KiB: Nostr, once for each message.
4. A receiver takes the job into the chat as if it had come over a channel: a known message id is not shown again, but `done` is given every time. `done` reaching the writer makes the message `delivered`.

A receiver opens a job only from an accepted contact or a friend, or treats it as a first message (question as today), never from a blocked one; `done` is given in every case, so that nodes let go.

## R9 — The service `call`

- `args` `{"v":1,"call":16 hex,"mode":"call"|"screen","person":card}`; `accept` args `{"ring":bool}`. Mode `screen` only for OWN (`unpaired` otherwise): no ringing; the asked side is a computer or phone whose screen is to be seen. Mode `call`: friend or accepted contact; stranger `unpaired`, blocked `hidden`, contact with `talk` `off` → `off`, in a call `busy`. OWN is turned away with `invalid`. Since 3.4 mode `screen` is a session of its own beside a call: R21.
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
- Mode `screen` from FRIEND, asked side a **phone**: let in with `{"ring":true}`; nothing is sent before its owner agreed. `take` comes after the owner's yes **and** Android's. A no is `{"t":"no"}`. 45 s without either: `timeout`. A computer before 3.4 answers `unpaired`; since 3.4 it asks its owner (R21).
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

## R16 — Masters and the directory

- **List** `masters.json`: `{"version":1,"updated_at":"YYYY-MM-DD","masters":[{"id","signal_url","api_url","region","lat"?,"lon"?}]}`, at most 8000 bytes and 32 entries. `id` and `region`: 1 to 32 of `a-z 0-9 -`. `signal_url`: `wss://host[:port]/path`; `api_url`: `https://host[:port]`; no user, query or fragment. `lat` -90 to 90, `lon` -180 to 180. An entry that breaks a rule is skipped; another version or broken JSON drops the file.
- **Order**: the compiled list, then entries of the cached or fetched list whose `id` and `signal_url` are both new, then masters that the directory named (in memory only). It is the same on every device.
- **Fetch**: `https://raw.githubusercontent.com/faycalrafa/ghostdesk/main/relay/masters.json`, 4 s, HTTPS only, no redirect: when no master of the list answers (then at most every 10 min), else 60 s after the start and every 24 h. Cache: `~/.config/ghostdesk/relay-masters.json` (0600).
- **Choice**: in order, `GET <api_url>/healthz` (4 s; 200 and `"status":"ok"`), then the WebSocket and the handshake (5 s). The first that does both is the source of truth. It is dropped when the connection ends or nothing came for 45 s; then the search starts from the top (a connection that ended within a minute of `welcome` counts as a master that did not answer, so the next one is asked). While it is not the first of the order, the earlier ones are tried every 10 min.
- **Messages**: JSON text, at most 64 KiB, field `type`. **Handshake**: client `{"type":"hello","v":1}` → `{"type":"nonce","master":id,"nonce":64 hex}` → `{"type":"prove","device":32 hex,"key":base64 P-256 point (65 bytes),"sig":base64}` → `{"type":"welcome","master":id,"region","open":bool}` or `{"type":"error","error":"not proved"}`. R22 may refuse. `sig`: the device key over `lightsout-master-v1\n` + master id + `\n` + nonce. The client signs the id **of its list**, never the one it was told, so that no master can pass a proof on. `device` is that of `key` (as in R7). A nonce is good once and for 30 s. `{"type":"ping"}` → `{"type":"pong"}`, every 20 s.
- **Directory**: `{"type":"directory","region"?,"lat"?,"lon"?}` → `{"type":"directory","source":{"id","region"},"masters":[entry of the list that is online],"relays":[N],"caches":[N],"total":{"relays":int,"caches":int}}`; `N` = `{"node_id","endpoint","region","capabilities":[…],"active_allocations":int,"reliability":0–100}`. At most 8 of each, ranked: same region first when no place is known, else distance; then load; then reliability, the higher first. `endpoint` is `""` for a node that only caches. Only nodes that passed a challenge (R17) are in it.
- **Place hint**: the client sends the coordinates that `/usr/share/zoneinfo/zone1970.tab` has for its own time zone, rounded to whole degrees; without them nothing. Its address is never looked up.
- **Distance**: relays by 3 STUN binding requests to `endpoint`; caching nodes by 3 × `{"type":"probe","node_id","n":int}` → the master passes `{"type":"probe","n","from":int}` to the node, which answers `{"type":"probe_ok","n","from"}`, and the client gets `{"type":"probe_ok","node_id","n"}`. `from` is a number of the master's own, good once, for 5 s and for that node only; only a listed caching node is asked, for at most 120 probes a minute and connection. 1500 ms; at most 8 nodes at a time; order: median, then load, then `node_id`; without an answer last and not used.
- **Relay for a client**: `{"type":"turn","node_id"}` → `{"type":"turn","node_id","urls":"turn:ip:port?transport=udp","username":"<expiry>:<first 16 hex of the device>","credential","ttl":3600}`; at most 10 a minute. The credential is made from the secret that the node gave the master (R17). A master with `OPEN_NODES=1` and a public address does the same for its own relay, with a secret made at its start. The client asks only relays with `turn`.

## R17 — Nodes and challenges

- **Register**, after `welcome` or with the operator's `auth_token`: `{"type":"register","node_id","endpoint"?,"region"?,"lat"?,"lon"?,"capabilities":["stun","turn","cache_node"],"active_allocations":int,"turn_secret"?}` → `{"type":"registered","node_id","state":"pending"}`. A proven device registers only under its own id; ids of 32 hex are refused to everybody else. With `SIGNAL_AUTH_TOKEN` set, devices are let in only with `OPEN_NODES=1`. Since 0.3 `OPEN_NODES` says only who may be a node, not who is let in. An id that lives on another connection is refused with `node_id in use`. `heartbeat` (every 15 s) and `unregister` work only on the connection that registered. `endpoint` must be a public IPv4 address, needed for `stun` and `turn`.
- `turn_secret`: 32 random bytes in hex, new at each start of the node; sent only over `wss`. The operator's `TURN_SECRET` never leaves the node.
- **Challenge**: at registration, then every 60 s ± 20 %: `{"type":"challenge","id":16 hex,"txn":24 hex?,"store":base64 of 1024 random bytes?,"recall":16 hex?}` → `{"type":"challenge_ok","id","seen":bool,"sha":64 hex?}` within 5 s.
  - *relay*: the master sends a STUN binding request with `txn` to `endpoint` (3 times, 300 ms apart) from a new socket. It needs a right answer **from** `endpoint` and `seen` true: so nobody registers a foreign server. Then it allocates with credentials from `turn_secret`, allows its own outside address, sends 16 random bytes from a second socket to the relayed address, needs them back in a Data indication, and ends the allocation.
  - *cache*: `sha` is the SHA-256 of the block stored under `recall`, the `id` of the challenge before. The first challenge only stores. The block does not count for any limit.
- **Score** for each node and capability class (`relay`, `cache`): the last 10 results; `reliability` = passes in percent. Listed after the first pass (for `cache`: the first right recall). Three failures in a row, or at least 5 results and under 60 %: the class is taken off at once, `{"type":"evicted","class","reason","retry_after":s}`, and it may not come back for 10 min, doubling with each time to 24 h, by node id and by address. A day without one clears it.
- **Check of a client**: `{"type":"selftest","id":16 hex,"endpoints":["ip:port" × 3]}`, all of one public address → a binding request to each from a new socket, → `{"type":"selftest","id","reached":[bool × 3]}`; once in 60 s. `{"type":"speed","id"}` → `{"type":"speed_go","id"}` → 32 × `{"type":"speed_part","id","data":base64 of 32 768 bytes}` → `{"type":"speed","id","ms":int}`, first part to last; once in 10 min. Both limits hold for one connection: until then the client uses its last speed again, and waits with the next `selftest`.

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
  - `ports`: `selftest` reached the main port and both opened ones. A relay that runs already is asked itself: its port is taken.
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
- **R8, step 3** becomes: 30 s without a `kept`, or at once after 10 s with no node in reach: the job goes to the 3 closest caching nodes other than this computer, **and**, up to 45 KiB, through Nostr as before (a phone is not at a master). A message that a node `kept` is not given again. Phones since 3.5.

## R20 — Downloads that go on (extends C4, "Large file")

- The reader's `args` get `"from":int` (0 to size − 1): the bytes it has. The holder that knows R20 answers `{"t":"blob","id","size","from":n}` and sends from there. A `blob` without `from` comes from an older holder: the reader starts its file again at 0 and sends no receipts.
- After each `0x70` packet the reader sends a receipt, kind `0x71`: 8 bytes, big-endian, all bytes of the file it has now. Others ignore the kind.
- The holder keeps at most `window` bytes without a receipt. `rate`: bytes by receipts, `rate = 0.7 rate + 0.3 (bytes / time)` over steps of at least 100 ms. `rtt`: from sending a packet to the receipt that covers it; `low` the least of the session. `window = rate × (low + 200 ms)`, never under 16 KiB nor over 4 MiB, 64 KiB before the first step.
- Packet size by `rate`: under 32 KiB/s 4 KiB, under 1 MiB/s 16 KiB, else 64 KiB; 16 KiB before the first step.
- The holder ends with `ended` when the receipt equals the size, or when no receipt came for 60 s. To a reader without `from` it sends as before and waits until the channel has been closed or 180 s have passed.
- A reader keeps the part while its app runs, and asks again after 2, 4, 8, 16, 32, then every 60 s; a new byte starts the row again. `missing`, `space` and `storage` end it.

## R21 — Live screens (replaces mode `screen` of R9 as a call)

- The service stays `call` with `"mode":"screen"`, so 3.3 understands it. Each side keeps **two** sessions: one of mode `call`, one of mode `screen`. `busy` counts within a mode; a phone whose screen is shared in a call answers `busy` to mode `screen`.
- New in `args`: `"want":"view"|"control"`; absent means `control` from a phone's or computer's 3.3.
- Mode `screen` from FRIEND to a **computer**: let in with `{"ring":true}` like a phone (R11). `take` comes after the owner's yes and choice. 45 s without either: `timeout`.
- `media` of the asked side gets `"what":"screen"|"window"`. `ask` `control` while `what` is `window` is answered with `say` no.
- `want` `control`: the asked side shares its whole screen only, and answers the later `ask` `control` with yes by itself.
- Datagrams of `reach` (`0x81`) carry no session: when both sessions run with one device, each datagram is given to both; ICE and DTLS drop what is not theirs.

## R22 — Who a server lets in, and how much

- `ACCESS` = `owner` (when absent), `invite`, `public`. After `prove` a device that is not let in gets `{"type":"error","error":"not allowed"}` and the connection ends. In `owner` and `invite` mode `welcome` has `"role":"owner"|"own"|"friend"|"guest"`, in `public` mode `"role":"public"`; always `"features":["post","wss","limits"]`.
- **What a device signs** (`prove`): the id of the server from the list (R16). A server added by a link or named by a friend has none there: the device signs an id made from the address it connects to, never one that somebody tells it. `<name>-<sha>`: at most 15 characters of the host in lower case, others as one `-`, then 16 hex digits of the SHA-256 of `host[:port]` without `:443`. A server takes its `MASTER_ID` and the id made from its `PUBLIC_URL`.
- **Owner**: `{"type":"enter","code":string ≤ 64}` right after `prove` in place of waiting for `welcome`: with the `SETUP_CODE`, while there is no owner, this device becomes the owner; with an invitation it becomes a guest. Wrong: `not allowed`. Five wrong codes from one address in 10 min: the address waits 10 min.
- Role `owner` and `own` may send: `{"type":"people_set","own":[ids],"friends":[ids]}` (whole lists, 64 and 512; the owner stays), `{"type":"invite","uses":1–50,"days":1–90}` → `{"type":"invite","code","till"}`, `{"type":"uninvite","code"}`, `{"type":"remove","device"}`, `{"type":"people"}` → `{"type":"people","own":[P],"friends":[P],"guests":[P],"invites":[{"code","left","till"}],"month":"YYYY-MM","bytes","limit"}`, `P` = `{"device","bytes","seen":day}`. Others get `not allowed`.
- Whoever is taken off loses connections and allocations within 5 s, and gets no new allocation with a credential that still lives (`403`). A code from a device that is already let in is not needed and not used up.
- **Mark** of a device: the first 16 digits of its id; it stands in the TURN username (`<expiry>:<mark>`) and counts all its connections and allocations together.
- **Limits**: speed in each direction by a bucket that holds one second and at least 256 KiB, what is over is dropped; bytes of the month (UTC), allocations, connections. Refused: TURN `486`; message `{"type":"limit","what":"month"|"allocations"|"connections"|"server","till":Unix s?}`. At the end of the month's bytes the allocations end.
- Files in `CACHE_DIR`, 0600: `access.json`, `usage.json` (`{"v":1,"month","marks":{mark: bytes},"before":{…}}`, written every 60 s and at the end).

## R23 — Knocks through a server

- A server passes what a Nostr relay passes for R6, and stores nothing. `{"type":"listen","keys":[x-only key of 64 hex, at most 2]}`; `{"type":"post","to":key,"data":base64 of ≤ 4096 bytes}` → `{"type":"posted","data"}` to every connection that listens to `to`, and `{"type":"post_ok","heard":int}` to the sender. 60 posts a minute for each device. `data` is the sealed record that also goes to kind 20445.
- A device is connected to at most 3 servers: the source of the directory (R16), and up to 2 others that let it in. It listens and posts on all. The order of R16 begins with the servers added by the owner of the device, then those a friend named, then the list.
- **Server link**: `lightsout://server?v=1&u=<wss address, percent-encoded>&c=<code>`. **Named by a friend**: `friend` `{"op":"card"}` and its answer get `"servers":[{"id","signal_url","api_url","region"}]`, at most 2, own servers whose friends switch is on (it is at first) and where the device is `owner` or `own`; the `id` in it is ignored. Kept in `servers.json` with `by` = the person.
- A knock goes at once to all servers, to Nostr and to the DHT. It waits for the DHT lookup only when no server is connected.

## R24 — The link over a relay (extends R6)

- One **allocation** (RFC 8656, UDP) for each device and relay, for all links. Made when a device is wanted that has no route, and when a knock comes; ended 60 s after the last link that needs it. The knock waits up to 1 s for it. Its relayed address is the **last** entry of `ep` in the knock and in `here`.
- **Permission** for every public address in the `ep` of the other side. During the first 3 s of a meeting nothing is sent through the relay and what comes from it waits; then it takes part.
- An old device needs to know nothing: the relayed address is one more address for its `LO1`.
- **Ways** of a stream between devices of 3.5: a knock and `here` with `"w":1`. Packets `LO2` ‖ the 8 bytes of `n` ‖ kind ‖ 32-bit number: 1 `ask`, 2 `back` (the same number), 3 `use`, 4 `at` (then up to 6 addresses of 6 bytes, the relayed one last). Each side sends on one way and takes packets from every way that answered an `ask`. At most 4 ways.
- **To a direct way**: from the relay, after 10 s, 30 s, then every 2 min, and 1 s after the network changed: `at`, then `ask` to each address every 200 ms for 3 s; three `back` in a row → `use`, and it sends there. An `at` is answered with an own `at`, at most every 2 s: most routers let the other side in only once we sent there too. Also 1 s after STUN shows another outside address. When a device's own network or address changes it also asks on the way in use, and tells `use` once that is answered, since the other side still sends to the old address.
- **To a relay**: no packet for 4 s while data waits, or `ask` unanswered three times → the best other way that answers; none within 1 s → a new allocation at the next relay, told by a record `{"t":"ways", …as knock, "l":the 16 hex digits of the link's n}` through servers and Nostr. `sig` over `lightsout-ways-v1\n` + n + `\n` + l + `\n` + target id + `\n` + at + `\n` + ep joined. It counts for a living link with that device only.
- That record is told again when the new relay is ready, and every 3 s while nothing answers. A relay that does not answer, or refuses the credential (`401`), loses it here: a new one is asked for with a fresh list. The only relay is made anew.
- The stream itself, its numbers and its TLS stay. 30 s of silence on all ways end it.
- What runs through a relay is sealed by the TLS of R6; the relay can drop it, not read or change it.

## R25 — TURN over port 443

- `wss://<server>/relay`: each binary message is one STUN message or one ChannelData, without padding, at most 1500 bytes; text ends the connection. The answer to `turn` for the server's own relay gets `"wss":"wss://host[:port]/relay"`. Login, allocation and limits are those of UDP; the client is the connection in place of its address.
- 10 s without a good `Allocate`: closed. At most 256 KiB wait for a client; what comes above that is dropped, as on a line that is full.
- Used when three STUN questions to the relay over UDP stay without an answer, and tried again over UDP after 10 min and at a change of network.
- The TLS is that of the web server in front, on the usual port with the usual certificate. The server speaks plain HTTP to it on 127.0.0.1.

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
