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
  them. At most 32 channels, 6 per device.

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
