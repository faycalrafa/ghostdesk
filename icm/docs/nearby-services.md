# Nearby services — protocol

Numbers are big-endian unless stated. "Asker" opens the connection, "host" is the device that is asked.

## C1 — Opening a service, and packets

- Transport: the existing TLS connection of nearby sharing (port 7445, both sides prove their key).
- First message, one JSON frame as today: `{"v":1,"type":"service","service":S,"name":N,"device":"desktop"|"phone","form":"tv"?,"user":U?,"args":{…}}`.
  `S` is 1 to 15 characters of `a-z`. `form` is optional; anything but `tv` counts as absent.
- Answer: `{"type":"accept","args":{…}}` or `{"type":"refuse","reason":R}` within 70 s. New reasons:
  `unpaired` (not allowed for this relation), `off` (switched off there), `full`, `permission`. Version 1.10
  answers `invalid`, shown as "Update GhostDesk on <name>."
- After `accept` both sides send packets: 4 bytes length (1 to 262 144, kind included), 1 byte kind, payload.
  Kind `0x00` is a ping without payload, every 10 s; 30 s without a packet ends the channel. Kind `0x01` is a
  JSON object with the field `t`, at most 65 536 bytes. An unknown kind or `t` is ignored.
- A service may name a quiet time: after that long without a packet other than a ping, sent or received,
  either side closes with `quiet`. Only `chat` does (15 s).
- Ending: `{"t":"bye","reason":R}`, then close. A queue holds 512 packets and 4 MiB; droppable packets push out
  the oldest droppable one. At most 12 droppable packets wait (240 ms of sound): a new one pushes out the oldest of
  them. At most 32 channels, 6 per device; at most 12 services. Over Bluetooth other limits apply (B3).

## C2 — `friend`, and who may do what

- `args` `{"op":"ask"}`: the host's owner is asked (60 s). `accept` makes both friends. `{"op":"end"}`: the host
  forgets the asker and answers `accept`; no question.
- Own devices are refused with `invalid`, removed ones with `unpaired`, and a 65th friend with `full`.
- Relation of a device: OWN (paired by account), else FRIEND (stored), else STRANGER.

| Service | OWN | FRIEND | STRANGER |
|---|---|---|---|
| `chat` | let in | let in | ask once, then remembered |
| `remote` | let in | ask, or let in when `remote` is on for this friend | `unpaired` |
| `walkie` status, join | let in when on, else `off` | the same | `unpaired` |
| `walkie` invite | ask | ask | `unpaired` |
| `folder` | let in; sees only shares that name it | the same | `unpaired` |
| `av` speaker | let in | ask | `unpaired` |
| `av` mic, camera | ask each time | ask each time | `unpaired` |
| `cast` | let in | ask | `unpaired` |
| `screen` | let in | ask each time | `unpaired` |

- `who` = `nobody` hides from all; `paired` admits OWN and FRIEND.

## C3 — Local hub API (Linux, this computer only)

- `POST /api/hub/ticket` (local key) → `{"ticket":64 hex}`; `GET /hub/enter/<ticket>` → 303 and cookie `gd_hub`.
- `GET /api/hub/state?since=V` → `{"version","self","devices","prompts","services"}`, waits up to 25 s.
- `POST /api/hub/prompt`, `/api/hub/friend`, `/api/hub/<service>/<action>` → 200 with an object, or
  `{"error":sentence}` with 400, 403, 404, 409 or 503.

## C4 — `chat`

- JSON both ways: `{"t":"msg","id":32 hex,"text":1–4000 code points,"at":ms}`, `{"t":"ack","id"}`. `id` is made by
  the writer and is what makes a message unique for that pair. `at` is only shown; order is that of arrival.
- The channel closes after 15 s without a message or an ack. A side that then still has a message waiting
  asks for a new one at once; after any other ending it waits until the device appears or a channel opens.

## C5 — `remote`

- `args` `{"use":"remote"|"gamepad"}`; `accept` args `{"form","text":bool,"pointer":bool,"nav":bool,"gamepad":bool}`.

| Kind | Payload |
|---|---|
| `0x10` action | action byte, down 0/1. 1 up, 2 down, 3 left, 4 right, 5 ok, 6 back, 7 home, 8 menu, 9 vol+, 10 vol−, 11 mute, 12 play/pause, 13 next, 14 previous, 15 stop, 16 forward, 17 rewind, 18 recent, 19 power |
| `0x11` move | dx, dy as signed 16 bit |
| `0x12` button | 0 left, 1 middle, 2 right; down 0/1 |
| `0x13` scroll | dx, dy as signed 16 bit, 120 is one notch |
| `0x14` text | 1 to 1 024 bytes UTF-8 |
| `0x15` key | down 0/1, modifiers (1 Shift, 2 Ctrl, 4 Alt, 8 Meta), DOM code in ASCII, at most 24 bytes |
| `0x20`, `0x21`, `0x22` | the whole gamepad message of the viewer, first byte included, byte order as there |

- Scroll is positive to the right and downwards, as in browsers.
- The page of this computer (C3): `remote/open {id,use?}`, `remote/events {id,packets}` (at most 64 base64
  strings, each the kind byte and then the payload, so a gamepad's first byte is there twice),
  `remote/close {id}`, and `remote/stop {id}` to end a device that controls this computer. State:
  `{"unavailable"?,"controllers":[{"id","name"}],"sessions":[{"id","state":"opening"|"open"|"closed","why",
  "text","pointer","nav","gamepad","need","untyped"}]}`.
- From the target: `{"t":"need","what":"accessibility"|"bluetooth"|"uinput"}`, `{"t":"untyped","count"}`.
- Moves, scrolls and gamepad states are droppable; the rest is not. Anything held is released 1 s after the
  last packet that holds it was repeated, and when the channel ends. Senders repeat held states every 250 ms.

## C6 — `walkie`

- `args`: `{"op":"status"}` → `accept` args `{"callsign","channels":[{"id":16 hex,"name","owner":callsign,"count"}]}`,
  then closed. `{"op":"join","channel","callsign"}` and `{"op":"invite","channel","name","callsign"}` stay open; the
  inviter is always the channel's owner.
- From the owner: `{"t":"members","list":[{"n":1–16,"callsign","you":bool}]}`, `{"t":"floor","n":0–16}` (0 is free),
  `{"t":"denied","why":"busy"|"wait"}`, `{"t":"kicked"}`. From members: `{"t":"talk","on":bool}`,
  `{"t":"invite","device":id}`. The end of the channel is `bye` with `ended`.
- Kind `0x30`: 16-bit sequence number, 640 bytes sound (S16LE, 16 kHz, mono, 20 ms). Droppable.
- Kind `0x31`: the same sequence count, then 1 to 400 bytes Opus of the same 20 ms (about 24 kbit/s). Droppable. A packet
  of another length or one that cannot be decoded is dropped. Everybody with Opus takes both kinds at any time.
- `"codecs":["opus"]` is in the `args` of `join` and `invite` and in the answers to them; absent means PCM only. The
  owner sends `{"t":"codec","name":"opus"|"pcm"}` to each new member right after `members` and to all on every change:
  `opus` only while every member and the owner have it. A member whose ability changes sends
  `{"t":"codecs","list":["opus"]}` or an empty list. A speaker sends what was said last, `pcm` before that, and `0x30`
  for a block that does not encode. The owner passes packets on as they are, never `0x31` to a member without Opus.
- Linux loads `libopus.so.0` when needed (the `.deb` recommends `libopus0`); without it the device has PCM only.
- Channel name 1 to 24 code points, callsign 1 to 16. 16 members with the owner. 60 s a talk, 1 s pause after.

## C7 — `folder`

- `accept` args `{"shares":[{"id","name","level"}]}`; sent again as `{"t":"shares",…}` when it changes.
- Requests carry `"r":1–2^31`; the answer repeats it. One transfer at a time in each channel.
  - `{"t":"list","r","share","path","after":name?}` → `{"t":"entries","r","list":[{"name","dir":bool,"size","mtime"}],"more":bool}`, 500 each
  - `{"t":"get","r","share","path"}` → `{"t":"file","r","size"}`, packets `0x40` in order, `{"t":"end","r"}`
  - `{"t":"put","r","share","path","size","replace":bool}` → `{"t":"ready","r"}`, packets `0x40` from the asker, `{"t":"end","r"}` → `{"t":"ok","r","name"}`
  - `{"t":"mkdir"|"delete"|"rename","r","share","path","to"?,"recursive"?}` → `{"t":"ok","r"}`
  - `{"t":"play","r","share","path"}` → the file is cast (C9) to the asker, `{"t":"ok","r","name"}`; needs what `get` needs, `slow` over Bluetooth, `busy` while another cast runs, `missing` where nothing can cast
  - `{"t":"cancel","r"}` ends a transfer. Failure: `{"t":"no","r","why":"permission"|"missing"|"exists"|"space"|"name"|"busy"|"storage"|"many"}`
- `path` uses `/`, is relative, and is empty for the share itself. Sizes are at most 2^53−1.
- `mtime` is Unix seconds. A page of `entries` may hold fewer than 500 (one JSON packet) with `more` true; `after`
  is the last name received. `to` is a whole path in the same share. `ok` of `put` and `mkdir` carries the new
  `name`. Deleting a folder that is not empty without `recursive` is `exists`. `cancel` gets no answer.

## C8 — `av`

- `args` `{"mode":"speaker"|"mic"|"camera","width"?,"height"?,"fps"?}`; the asker is the user of the other device.
- Kind `0x50` sound: 16-bit sequence number, 20 ms S16LE at 48 kHz; stereo for `speaker`, mono for `mic`.
  Kind `0x51` picture: one JPEG, at most 262 143 bytes. Both droppable.
- `{"t":"mute","on"}`, `{"t":"volume","level":0–100}`, `{"t":"camera","facing":"front"|"back","torch":bool}`,
  `{"t":"size","width","height","fps"}` (from the camera when it changes).

## C9 — `cast`

Source: Linux and Android. Receiver: Linux (in the browser) and Android (its own player, phones and TVs, with the same
paths and clock). A file asked for with `play` of C7 is cast the same way.

- `args` `{"port","token":64 hex,"title":1–200 bytes,"kind":"video"|"audio"|"image","mime","live":bool}`. The receiver uses
  the address of this connection, never one from the message.
- Control both ways: `{"t":"cmd","do":"play"|"pause"|"seek"|"stop","pos":ms}`; from the source
  `{"t":"clock","playing","pos":ms,"dur":ms or 0}`; from the receiver
  `{"t":"state","at":"loading"|"playing"|"paused"|"ended"|"format"|"lost","pos","dur"?,"hidden"?}`;
  from a page being closed `{"t":"bye"}`.
- The source sends the first `clock` once it serves the receiver's address: the receiver opens its player only
  then. A page sends its `state` and `cmd` objects with `POST /c/<token>/state`; the channel takes both too.
  A receiver whose page is silent for 10 s (120 s before it first appears, 90 s once it said `hidden:true`, as a
  background tab speaks seldom) has left; `bye` ends it at once. A page sends `state` at once when it is hidden or shown.
- `GET /c/<token>/clock` is the `clock` object with `title`, `kind`, `mime`, `live` and `stop`.
- HTTP on the source's temporary port, only with the token and from the receiver's address:
  `GET /c/<token>/` (page), `/c/<token>/cast.css|cast.js|ghost.js|ghost.css|hls.light.min.js`, `/c/<token>/media` (ranges),
  `/c/<token>/r/<n>` (parts of a playlist), `GET /c/<token>/clock`, `POST /c/<token>/state` (with `Origin` of the page).
- Plain HTTP, because browsers trust no certificate of a device at home: whoever can listen on the local
  network can see what is cast. Over Tailscale it is encrypted.

## C10 — `screen`

One picture of the other device's screen, at its full pixel size.

- `args` `{}`; `accept` args `{}`. OWN is let in, FRIEND is asked each time, STRANGER gets `unpaired`. A fast route
  only (`slow`). One at a time (`full`).
- The host then sends `{"t":"image","type":"image/png","width","height","bytes"}`, then kind `0x60` packets of at most
  262 143 bytes, in order, together exactly `bytes`, then `bye` with `ended`. `bytes` is 1 to 33 554 432; `width` and
  `height` 1 to 16 384.
- Reasons: `unavailable` (locked, screen off, or no way to take it), `permission` (accessibility service off, or no
  saved screen permission of the desktop), `timeout` (15 s from `accept` to the last byte, checked by both sides).
- The asker checks the PNG signature and that the size in `IHDR` equals `width` and `height`.
- The host's owner sees a notification after each picture.

## Discovery, pairing, files and limits

| Item | Value |
|---|---|
| Nearby sharing | DNS-SD `_ghostdesk-share._tcp`, instance `GhostDesk <id>`, TXT `v`, `id`, `name`, `type`, `user` (only with an account and `who` = `everyone`), `form` (`tv` on a television, else absent); TLS 1.2+ with a P-256 key on both sides; `id` = first 32 hex digits of the key's SHA-256, device code = first 16 as `XXXX-XXXX-XXXX-XXXX` |
| Nearby hello | After the TLS handshake, instead of an offer: `{"v":1,"type":"hello","name","device":"desktop"\|"phone","port","user","ips"?,"peers"?}`; a hidden asker leaves out all but `v` and `type`. Answer `{"type":"hello","name","device","user","ips"?,"peers"?}`, or `refuse` (`hidden`, `limit`; 1.7 says `invalid`), 10 s in all. Optional `ips` (max 8) and `peers` (`[{"port","ips"}]`, max 16 × 4) carry non-loopback LAN and Tailscale `100.64.0.0/10` IPv4s for mesh gossip (untrusted until mutual TLS succeeds); always asked on port `7445` unless hinted |
| Nearby routes | `lan`, `direct`, `tailnet`, `bluetooth`, in that order (B6); `lan` gets 2 s when another route remains; the `id` must match on each. `GET /api/nearby` gives `"via"`: `lan`, `direct`, `tailscale` or `bluetooth` |
| Nearby account | Username 2 to 32 code points and at most 63 bytes, spaces trimmed, no control characters or U+0300–U+036F; compared with ASCII letters lowered. Passkey 8 to 64 code points, easy ones refused. Secret = hex PBKDF2-HMAC-SHA256(NFC passkey, `ghostdesk-account\|<folded username>`, 600000 rounds, 32 bytes). `user` is optional in mDNS, `hello`, `offer`, `pair` and `connect`; an invalid one counts as absent |
| Nearby pairing | `{"v":1,"type":"pair","method":"account","name","device","user","a"}`, then `challenge`, `proof`, `paired`: SRP-6a, 3072-bit group of RFC 5054, SHA-256, with the secret as passkey and a random 16-byte salt for the verifier. Refusals `nopasskey`, `passkey`, `limit`, `busy`, `hidden` (also a removed device). The 1.9 methods `compare` and `passkey` get `hidden`; `invalid` means `version`. `{"v":1,"type":"unpair"}` drops the sender, answer `done` |
| Nearby automatic pairing | Listed, unpaired, not removed devices with the same username, one at a time; checked on changes and every 5 s. The smaller id asks at once, the other after 15 s. `busy`: after 5 s; `unreachable`, `hidden`, or `connection`/`timeout` before the proof: 60 s doubling to 15 min; otherwise not again until the account changes or a restart |
| Nearby connect | `{"v":1,"type":"connect","name","device","user"}`. A computer answers `{"type":"access","port","token","url"}` or `refuse` (`declined`, `timeout`, `busy`, `limit`, `hidden`, `unavailable`, `invalid`). Locally `port` and 64-hex `token`, `url` only with Tailscale Serve; over Tailscale only `url` (`https://<labels>.ts.net[:port]`). Opened as `http://<address>:<port>/t/<token>`. Paired: at once; others: after `Allow`, 60 s. Phones refuse |
| Access grants | Memory only, bound to device id and IPv4 address, compared in constant time. Paired: end 24 h after last use; others: 120 s idle without an open session, 12 h in all; at most 64. Ended by removal, account change, shutdown. While the direct port is open only for grants, the QR token is refused |
| Nearby pairing limits | 10 s per step, 60 s for people; 64 paired and 64 removed devices. Five wrong passkeys in 10 min over all devices pause pairing for 10 min, doubled within a day up to 24 h |
| Nearby files | `who` (`everyone`, `paired`, `nobody`; damaged means `nobody`) and `setupDone` in `nearby.json`, Android in `settings.json`; `nearby-bluetooth-off` (Linux: present while the owner has Bluetooth switched off); `nearby-account.json` and `nearby-devices.json`, Android `account.json` and `devices.json` in `noBackupFilesDir/nearby`; 0600, atomic. The 1.9 files are never read and are deleted once an account is saved |
| Nearby limits | 256 files, 64 KiB of file list; answer 60 s; 1 KiB per 30 s; 64 MiB spare space; 8 connections (3 per address), 3 waiting requests (1 per device and address), 64 listed devices (8 per address); 3 refusals or timeouts in 10 min block the address for 10 min |
| Nearby peers | Only private or link-local addresses inside a subnet of an own Wi-Fi or Ethernet interface, plus loopback; and Tailscale: a peer inside `100.64.0.0/10` whose connection uses this device's own Tailscale address, any other use of that range being refused. They can only ask who this is, ask to pair, ask to send files and ask to control; with `paired`, strangers get none of these. Files of paired devices start without asking, and paired devices get an access grant without asking; strangers get one only after `Allow` |

## B1 — Bluetooth advertisement

- Service UUID `000b8e9e-40eb-476e-93cd-23d27e4d3d17`, 10 bytes of service data:
  `[1 version=1][2 PSM, big-endian][1 flags][6 hint]`. Flags: `0x01` computer, `0x02` open to strangers (`who` =
  `everyone`), `0x04` can open a Wi-Fi network.
- Hint: the first 6 bytes of HMAC-SHA-256(key, big-endian u64 of Unix seconds / 3600) with
  key = HKDF-SHA-256(account secret, no salt, info `ghostdesk-ble-v1`, 32 bytes). Without an account: 6 random bytes,
  new every hour. Name and id are told only inside TLS. Vectors: `tests/fixtures/ble-hints.json`.

## B2 — Bluetooth connection

- L2CAP LE connection-oriented channel, security low, receive size 4096. The TLS of nearby sharing on top, both keys
  proved; no Bluetooth pairing and no system window. Android 10 or newer.
- A device connects when the hint matches the hour before, this one or the next, or while its owner has the device
  list open and flag `0x02` is set.
- Linux never powers an adapter on by itself. Android searches only while `Find devices without Wi-Fi` is agreed,
  and pauses searching while it is a Bluetooth controller.
- Unpaired devices over Bluetooth share one strike bucket (phones change their address): 10 strikes in 10 minutes
  block them for 10 minutes.

## B3 — What runs over Bluetooth

- Alone: pairing, `friend`, `chat`, `remote` with gamepad, `walkie` with Opus only, files up to 1 MiB together,
  `folder` `list`, and `link`.
- Needs a faster route (the caller opens `link`; a receiver over Bluetooth refuses with `slow`): larger files, the
  other `folder` operations, `av`, `cast`, `screen`, and walkie-talkie without Opus.
- A request to view the screen is never accepted over Bluetooth (`unavailable`; grants are bound to an address): the
  asker opens `link` first.
- Limits: 64 KiB queued for each channel (not 4 MiB), file chunks of 4 KiB (not 256 KiB), one channel for each device
  and service, 4 devices.

## B4 — The service `link` (direct Wi-Fi)

- Own devices and friends; a stranger gets `unpaired`. A computer without Wi-Fi or `nmcli` answers `radio`, one that
  is already busy with another device `busy`.
- `args` `{"op":"wifi","can":["host","join"],"inuse":bool}` (`inuse`: the asker is a computer whose one Wi-Fi card
  is connected). `accept` args `{"role":"host","ssid","pass","port"}` when the asked device hosts, or
  `{"role":"join"}`. A computer hosts before a phone; between two computers the one without Wi-Fi in use.
- Whoever hosts sends `{"t":"net","ssid","pass","port"}` once the network is up. The other joins, reaches it and
  sends `{"t":"up","ip","port"}`; the host answers `{"t":"up"}`. Failure: `{"t":"fail","why"}` with `busy`,
  `denied`, `radio` or `timeout` (30 s).
- A computer's network is `GhostDesk-` and 4 characters with 16 random characters as passphrase; a phone uses the
  name and passphrase Android gives its local-only hotspot. A passphrase is never on a command line or in a log.
- The network ends 60 s after its last transfer, folder, `av`, `cast` or screen use, or with the `link` channel.
- Linux: `nmcli` (`GHOSTDESK_NMCLI` replaces it in tests), connections `GhostDesk-Direct` (hosting) and
  `GhostDesk-Join`; `link-restore.json` puts the old network back after a crash. A phone without the permission to
  open a hotspot only joins.

## B5 — Leaving the own Wi-Fi

A computer that is asked and would host with its one, connected Wi-Fi card asks its owner first, as a prompt with
`service` `link`: "To reach <name>, this computer leaves its Wi-Fi for a while." A friend's request that would make
such a computer join the friend's network asks the same way; only the owner's own devices may do that unasked.
Starting the action is the consent on the asking side. Wired computers and idle Wi-Fi are not asked.

## B6 — Routes

`lan`, then `direct`, then `tailscale`, then `bluetooth`. Device cards say `Bluetooth` or `Direct Wi-Fi`.

## Local hub state for Bluetooth and `link` (C3)

- `ble` `{"state":"unavailable"|"off"|"on","on":bool}`: the adapter and the owner's switch. Each device has `route`:
  `bluetooth`, `direct` or `""`.
- `services.link` `{"state":"off"|"asking"|"starting"|"up"|"ending","device","name","hosting","why"}`; `why` is empty,
  `busy`, `denied`, `radio`, `timeout` or `ended`.
- Actions: `link/cancel`, `link/bluetooth` `{"on":bool}` (stored), `link/bluetooth-on` (powers the adapter). On a
  computer the switch is on until switched off; on Android it is off until agreed.
