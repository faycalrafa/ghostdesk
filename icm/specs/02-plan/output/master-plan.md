# Master plan — Together: one app for every device in the room (2.0.0, Revised Scope & Hardening)

- Run slug: `together` (the archive folder becomes `icm/_archive/runs/YYYY-MM-DD-together/`)
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: approved 2026-12-26 by Faycal Rafa (slices 39 to 55; push and release are asked again)

## Goal

Finish 2.0.0 with what slices 1 to 38 built, repaired and safe to use every day: a steady picture on the LAN, one KDE permission, one card for each computer, short and honest connections, clear voice. Casting from the hub and from Android, and Android TV (the former slices 39 to 43) move unchanged to `icm/docs/cast-and-tv-plan.md` for 2.2.0. Before that comes 2.1.0, devices without a shared network: `icm/docs/no-network-plan.md`.

## Corrections to the audit of 2026-12-25

Checked against the code, this computer and fresh builds on 2026-12-26:

| Audit | Checked |
|---|---|
| Set the browser's buffer to 0 on the LAN | Wrong way round. It is 0 below 3 ms already, and that is the likely fault (slice 40) |
| Restrict clear text to private addresses | Android's rules hold names, not address ranges. Dropped; tokens leave the backup instead (slice 48) |
| Turn the webcam picture by its angle | A turned picture has a size that the Linux webcam refuses. It is turned inside the same size (slice 48) |
| `plain()` leaks a scope | It ends by itself. No change |
| Pairing order in `tr_nearby_pair_asked.c` | `n->pair` is cleared in time. Only the test races (slice 54) |
| The release build was never tried with R8 | It passes. Lint hides 12 errors (slice 54) |
| KDE: name of the service | Confirmed in the portal's binary. The switch in the panel is what starts the host outside the service (slices 43 to 45) |

## How it fits together

- **One foundation, eight services.** Slices 9 to 15 build an encrypted channel, friends, and a local page.
  Every feature after that is a service on that channel with the same three parts: Linux engine, Linux
  page, Android engine and screen.
- **Order.** Each slice leaves both builds passing. Linux and Android versions of one feature follow each other,
  so the second one is checked against the first one's packets (shared fixtures in `tests/fixtures/`).
- **Commits.** Each passing slice is committed locally, so a rollback touches that slice only. Nothing is
  pushed before `04-verify` passes.
- **Execution.** One fresh subagent per slice, in order, never two at once
  (`icm/_rules/01-change-pipeline.md` §4). A failed slice stops the run.
- **Two repositories.** Slices 2 and 3 are in `/home/faycal/Documents/icm-template`, all others here.
- **Windows** gets nothing in this run, except that it must still build and its tests run in CI.

## Inputs read

- `AGENTS.md`, `linux/CONTEXT.md`, `android/CONTEXT.md`, `tests/CONTEXT.md`
- `icm/_rules/00` to `05`, `07`, `08`, `09`, `11`, `12`; the template's `13-design-language.md` and `AGENTS.md`
- Linux: `src/nearby/` (`tr_nearby.h`, `_receive.c`, `_access.c`, `_trust.c`, `_send.c`, `_wire*.h`, `_tls.h`, `_account.h`),
  `src/host/tr_host_nearby.c`, `tr_host_http.c`, `tr_host_internal.h`, `tr_host_media.c`, `src/input/*.h`,
  `src/tailhttp/tailhttp.h`, `src/util/tr_curl.h`, `src/tr_audio_pipewire.c`, `src/panel/` headers and `tr_panel_rows_view.c`, `CMakeLists.txt`
- Android: `nearby/` (`NearbyHub`, `NearbyListener`, `NearbyReceive`, `NearbyTrust`, `NearbyWire`, `NearbyAccess`, `NearbyService`, `NearbyNeeds`),
  `AppNav`, `MainActivity`, `ui/hub/*`, `data/Models`, `SettingsRepository`, `ControllerState`, manifest, Gradle files
- GhostAssist: `domain/GhostModels.kt`, `companion/GhostVectorCanvas.kt`, `GhostThunderEffect.kt`, `GhostCompanionBrain.kt`

## Slice checklist

Executed top to bottom, one fresh subagent per slice. A box is ticked only after that slice's
verification passes.

**Rules and mascot**

- [x] Slice 1 — Cut testing rules, one release
- [x] Slice 2 — Same rules in ICM template
- [x] Slice 3 — Mascot pack in ICM template
- [x] Slice 4 — Ghost in the web viewer
- [x] Slice 5 — Ghost in the Android app
- [x] Slice 6 — Ghost in the Linux panel

**No QR**

- [x] Slice 7 — Remove QR on Linux
- [x] Slice 8 — Remove QR on Android

**Foundation: channels, friends, local page**

- [x] Slice 9 — Service protocol document and parser
- [x] Slice 10 — Service channels on Linux
- [x] Slice 11 — Service channels on Android
- [x] Slice 12 — Friends on Linux
- [x] Slice 13 — Friends on Android
- [x] Slice 14 — Local hub API on Linux
- [x] Slice 15 — Local hub page and panel entry

**Chat**

- [x] Slice 16 — Chat service on Linux
- [x] Slice 17 — Chat page on Linux
- [x] Slice 18 — Chat on Android

**Remote and gamepad**

- [x] Slice 19 — Remote target on Linux
- [x] Slice 20 — Remote page on Linux
- [x] Slice 21 — Remote, trackpad, keyboard on Android
- [x] Slice 22 — Gamepad without a picture
- [x] Slice 23 — Android as remote target
- [x] Slice 24 — Phone as Bluetooth controller

**Walkie-talkie**

- [x] Slice 25 — Sound input and output on Linux
- [x] Slice 26 — Walkie-talkie service on Linux
- [x] Slice 27 — Walkie-talkie page on Linux
- [x] Slice 28 — Walkie-talkie service on Android
- [x] Slice 29 — Walkie-talkie screen on Android

**Shared folders**

- [x] Slice 30 — Shared folders on Linux
- [x] Slice 31 — Shared folders page on Linux
- [x] Slice 32 — Shared folders engine on Android
- [x] Slice 33 — Shared folders screens on Android

**Speaker, microphone, webcam**

- [x] Slice 34 — Speaker, microphone, webcam on Linux
- [x] Slice 35 — Speaker, microphone, webcam on Android
- [x] Slice 36 — Sound and camera controls

**Casting (Linux CLI + Browser Receiver shipped in 2.0.0; Hub Cast UI & Android Cast deferred to 2.2.0)**

- [x] Slice 37 — Cast source on Linux
- [x] Slice 38 — Cast control and browser player
- [x] Slice 39 — Background tab keeps its cast

**Stutter on the LAN**

- [x] Slice 40 — Viewer: LAN buffer and honest warning
- [x] Slice 41 — TailRTC: paced keyframes on a LAN
- [x] Slice 42 — Host: local path first, and its own id

**KDE permission window**

- [x] Slice 43 — One service name
- [x] Slice 44 — Every start goes through the service
- [x] Slice 45 — KDE asks once

**Android: computers and safety**

- [x] Slice 46 — Android: one card for one computer
- [x] Slice 47 — Android: fastest address opens
- [x] Slice 48 — Android: tokens, camera, service types

**Connections and voice**

- [x] Slice 49 — Quiet chat connections close
- [ ] Slice 50 — Voice: exact clock, no old sound
- [ ] Slice 51 — Voice: Opus on Linux
- [ ] Slice 52 — Voice: Opus on Android

**Solid ground**

- [ ] Slice 53 — Linux: no disk or camera work under the big lock
- [ ] Slice 54 — Checks that cannot be missed

**Finish**

- [ ] Slice 55 — Site, catalog, contexts, history

## Contracts

Slice 9 copies this section to `icm/docs/nearby-services.md`, which later slices read.
Numbers are big-endian unless stated. "Asker" opens the connection, "host" is the device that is asked.

### C1 — Opening a service, and packets

- Transport: the existing TLS connection of nearby sharing (port 7445, both sides prove their key).
- First message, one JSON frame as today: `{"v":1,"type":"service","service":S,"name":N,"device":"desktop"|"phone","form":"tv"?,"user":U?,"args":{…}}`.
  `S` is 1 to 15 characters of `a-z`. `form` is optional; anything but `tv` counts as absent.
- Answer: `{"type":"accept","args":{…}}` or `{"type":"refuse","reason":R}` within 70 s. New reasons:
  `unpaired` (not allowed for this relation), `off` (switched off there), `full`, `permission`. Version 1.10
  answers `invalid`, shown as "Update GhostDesk on <name>."
- After `accept` both sides send packets: 4 bytes length (1 to 262 144, kind included), 1 byte kind, payload.
  Kind `0x00` is a ping without payload, every 10 s; 30 s without a packet ends the channel. Kind `0x01` is a
  JSON object with the field `t`, at most 65 536 bytes. An unknown kind or `t` is ignored.
- Ending: `{"t":"bye","reason":R}`, then close. A queue holds 512 packets and 4 MiB; droppable packets push out
  the oldest droppable one. At most 32 channels, 6 per device.

### C2 — `friend`, and who may do what

- `args` `{"op":"ask"}`: the host's owner is asked (60 s). `accept` makes both friends. `{"op":"end"}`: the host
  forgets the asker and answers `accept`; no question.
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

### C3 — Local hub API (Linux, this computer only)

- `POST /api/hub/ticket` (local key) → `{"ticket":64 hex}`; `GET /hub/enter/<ticket>` → 303 and cookie `gd_hub`.
- `GET /api/hub/state?since=V` → `{"version","self","devices","prompts","services"}`, waits up to 25 s.
- `POST /api/hub/prompt`, `/api/hub/friend`, `/api/hub/<service>/<action>` → 200 with an object, or
  `{"error":sentence}` with 400, 403, 404, 409 or 503.

### C4 — `chat`

- JSON both ways: `{"t":"msg","id":32 hex,"text":1–4000 code points,"at":ms}`, `{"t":"ack","id"}`. `id` is made by
  the writer and is what makes a message unique for that pair. `at` is only shown; order is that of arrival.

### C5 — `remote`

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

- From the target: `{"t":"need","what":"accessibility"|"bluetooth"|"uinput"}`, `{"t":"untyped","count"}`.
- Moves, scrolls and gamepad states are droppable; the rest is not. Anything held is released 1 s after the
  last packet that holds it was repeated, and when the channel ends. Senders repeat held states every 250 ms.

### C6 — `walkie`

- `args`: `{"op":"status"}` → `accept` args `{"callsign","channels":[{"id":16 hex,"name","owner":callsign,"count"}]}`,
  then closed. `{"op":"join","channel","callsign"}` and `{"op":"invite","channel","name","callsign"}` stay open; the
  inviter is always the channel's owner.
- From the owner: `{"t":"members","list":[{"n":1–16,"callsign","you":bool}]}`, `{"t":"floor","n":0–16}` (0 is free),
  `{"t":"denied","why":"busy"|"wait"}`, `{"t":"kicked"}`. From members: `{"t":"talk","on":bool}`,
  `{"t":"invite","device":id}`. The end of the channel is `bye` with `ended`.
- Kind `0x30`: 16-bit sequence number, 640 bytes sound (S16LE, 16 kHz, mono, 20 ms). Droppable.
- Channel name 1 to 24 code points, callsign 1 to 16. 16 members with the owner. 60 s a talk, 1 s pause after.

### C7 — `folder`

- `accept` args `{"shares":[{"id","name","level"}]}`; sent again as `{"t":"shares",…}` when it changes.
- Requests carry `"r":1–2^31`; the answer repeats it. One transfer at a time in each channel.
  - `{"t":"list","r","share","path","after":name?}` → `{"t":"entries","r","list":[{"name","dir":bool,"size","mtime"}],"more":bool}`, 500 each
  - `{"t":"get","r","share","path"}` → `{"t":"file","r","size"}`, packets `0x40` in order, `{"t":"end","r"}`
  - `{"t":"put","r","share","path","size","replace":bool}` → `{"t":"ready","r"}`, packets `0x40` from the asker, `{"t":"end","r"}` → `{"t":"ok","r","name"}`
  - `{"t":"mkdir"|"delete"|"rename","r","share","path","to"?,"recursive"?}` → `{"t":"ok","r"}`
  - `{"t":"cancel","r"}` ends a transfer. Failure: `{"t":"no","r","why":"permission"|"missing"|"exists"|"space"|"name"|"busy"|"storage"|"many"}`
- `path` uses `/`, is relative, and is empty for the share itself. Sizes are at most 2^53−1.

### C8 — `av`

- `args` `{"mode":"speaker"|"mic"|"camera","width"?,"height"?,"fps"?}`; the asker is the user of the other device.
- Kind `0x50` sound: 16-bit sequence number, 20 ms S16LE at 48 kHz; stereo for `speaker`, mono for `mic`.
  Kind `0x51` picture: one JPEG, at most 262 143 bytes. Both droppable.
- `{"t":"mute","on"}`, `{"t":"volume","level":0–100}`, `{"t":"camera","facing":"front"|"back","torch":bool}`,
  `{"t":"size","width","height","fps"}` (from the camera when it changes).

### C9 — `cast`

- `args` `{"port","token":64 hex,"title":1–200 bytes,"kind":"video"|"audio"|"image","mime","live":bool}`. The receiver uses
  the address of this connection, never one from the message.
- Control both ways: `{"t":"cmd","do":"play"|"pause"|"seek"|"stop","pos":ms}`; from the source
  `{"t":"clock","playing","pos":ms,"dur":ms or 0}`; from the receiver
  `{"t":"state","at":"loading"|"playing"|"paused"|"ended"|"format"|"lost","pos"}`.
- HTTP on the source's temporary port, only with the token and from the receiver's address:
  `GET /c/<token>/` (page), `/c/<token>/cast.css|cast.js|hls.light.min.js`, `/c/<token>/media` (ranges),
  `/c/<token>/r/<n>` (parts of a playlist), `GET /c/<token>/clock`, `POST /c/<token>/state` (with `Origin` of the page).
- Plain HTTP, because browsers trust no certificate of a device at home: whoever can listen on the local
  network can see what is cast. Over Tailscale it is encrypted.

## Slice 1 — Cut testing rules, one release

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `icm/_rules/04-testing-and-verification.md` | edit | `## 2`, `## 3`, `## 6`, `## 7` |
| `icm/_rules/08-git-and-release.md` | edit | `## 2. Version bump`, `## 3. Push rule` |
| `icm/_rules/09-deployment.md` | edit | `## 3. Sequence`, `## 4. Irreversible actions` |
| `icm/_rules/01-change-pipeline.md` | edit | `## 6` step 5, new `## 7. End of a run` |
| `icm/_rules/02-auto-plan.md` | edit | `## 3` item 4 and the paragraph on the version bump |
| `icm/specs/04-verify/CONTEXT.md` | edit | `## Process` steps 2, 3, 8 |
| `AGENTS.md` | edit | `## Non-negotiables`, `auto-proceed` bullet |
| `tests/CONTEXT.md` | edit | `## Invariants and gotchas`, last bullet |

**Edit instructions**

1. In `04` §2 replace the title with "Test what can hurt" and the text with: tests are required for authentication, permissions, pairing, wire formats, parsers of foreign input, storage and file paths; they are optional for screens, wording, styling and combinations of options. One happy path and the dangerous failures are enough. Never delete a passing test unless its feature is removed.
2. In `04` §3 add "Two levels": a slice runs its build and only the tests of the code it changed; the full suites of `11` run once per run, in `04-verify`. Add: `.blocks/web-shots.py`, `live-fps.py`, `nearby-e2e.py`, `android-shots.py`, `tests/web_smoke.py` and emulators run only when the owner asks for them.
3. In `04` §6 limit the audit to one list of findings with severity, at most 15 lines, once per run; in §7 delete "covering every testable new or changed feature and option" and refer to §2.
4. In `08` §2 replace "increment the version in the same change" with "raise the version once per run, in the first slice that changes runtime code; later slices of that run keep it". Keep "never reuse a released version". In `09` §3 add as step 0: "One run makes one release. Slices, fixes found by 04-verify and CI repairs before the tag never make another one; a failed release job is repaired under the same version while nothing was published, and with a PATCH version otherwise."
5. In `01` add `## 7. End of a run`: order is full checks, archive, commit, push to `main`, CI green, one release, local host update. "Only then, and never before, list each new feature in one line with how to reach it, and ask once whether the owner wants to test them." In §6 step 5 refer to §7.
6. In `AGENTS.md` replace the version bullet's first sentence with "Raise the version once and release once per run" and add "Ask the owner to test only after the push to `main`, with the list of new features (`icm/_rules/01-change-pipeline.md` §7)". Keep the file under 60 lines. In `tests/CONTEXT.md` replace the last bullet with "What needs a test: `icm/_rules/04-testing-and-verification.md` §2". Align `02` and `04-verify/CONTEXT.md` with the same wording.

**Do not touch**

- `.github/workflows/` — CI keeps running everything; it does not slow the work here
- any file in `tests/`, `linux/tests/`, `android/app/src/*Test/` — no test is deleted in this slice

**Verification**

```bash
python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py
! grep -n "every new or changed feature, setting" icm/_rules/04-testing-and-verification.md
```

Pass when: every command exits 0.

**Line cap and boundaries**

- Each rule stays under 200 lines, `AGENTS.md` under 60, `CONTEXT.md` files under 80. Rules may link to each other; none repeats another one's text.

**Context Sync and rollback**

- Sync: the rules are the documentation; one line in `icm/docs/history.md` follows in slice 44.
- Rollback: `git checkout -- icm/_rules/04-testing-and-verification.md icm/_rules/08-git-and-release.md icm/_rules/09-deployment.md icm/_rules/01-change-pipeline.md icm/_rules/02-auto-plan.md icm/specs/04-verify/CONTEXT.md AGENTS.md tests/CONTEXT.md`.

## Slice 2 — Same rules in ICM template

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `/home/faycal/Documents/icm-template/icm/_rules/04-testing-and-verification.md` | edit | `## 2`, `## 3`, `## 6`, `## 7` |
| `/home/faycal/Documents/icm-template/icm/_rules/08-git-and-release.md` | edit | `## 2` |
| `/home/faycal/Documents/icm-template/icm/_rules/09-deployment.md` | edit | `## 3` |
| `/home/faycal/Documents/icm-template/icm/_rules/01-change-pipeline.md` | edit | `## 6` step 5, new `## 7. End of a run` |
| `/home/faycal/Documents/icm-template/icm/_rules/02-auto-plan.md` | edit | `## 3` |
| `/home/faycal/Documents/icm-template/icm/specs/04-verify/CONTEXT.md` | edit | `## Process` |
| `/home/faycal/Documents/icm-template/AGENTS.md` | edit | `## Non-negotiables`, tests bullet |

**Edit instructions**

1. Repository: `/home/faycal/Documents/icm-template`. First run `git -C /home/faycal/Documents/icm-template pull --rebase origin main`; stop with `fail: deviation — template has local changes` when it is not clean.
2. Read the same five rule files in `/home/faycal/perso/ghostdesk/icm/_rules/` as changed by slice 1 and carry over the changed sections, without GhostDesk's names, paths, ports or script names: write "slow end-to-end, emulator and screenshot scripts" instead of the list of `.blocks`.
3. In `AGENTS.md` replace "Always write automated tests when possible for every feature or option" with "Test what can hurt: security, wire formats, parsers, storage, permissions", and add the bullet "One version and one release per run; ask the owner to test only after the push to `main`".

**Do not touch**

- GhostDesk's own rules — finished in slice 1
- GhostAssist — it takes the rules over in a run of its own

**Verification**

```bash
(cd /home/faycal/Documents/icm-template && python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py --require-clean-specs)
! grep -rniE "ghostdesk|7442" /home/faycal/Documents/icm-template/icm/_rules
```

Pass when: every command exits 0.

**Line cap and boundaries**

- Rules under 200 lines, `AGENTS.md` under 60. The template never names a project.

**Context Sync and rollback**

- Sync: `icm/docs/history.md` of the template gets its line in slice 3.
- Rollback: `git -C /home/faycal/Documents/icm-template checkout -- icm/_rules/04-testing-and-verification.md icm/_rules/08-git-and-release.md icm/_rules/09-deployment.md icm/_rules/01-change-pipeline.md icm/_rules/02-auto-plan.md icm/specs/04-verify/CONTEXT.md AGENTS.md`.

## Slice 3 — Mascot pack in ICM template

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `/home/faycal/Documents/icm-template/icm/_rules/14-mascot.md` | create | the mascot rule |
| `/home/faycal/Documents/icm-template/icm/docs/mascot/CONTEXT.md` | create | pack index |
| `/home/faycal/Documents/icm-template/icm/docs/mascot/moods.md` | create | the 17 moods |
| `/home/faycal/Documents/icm-template/icm/docs/mascot/drawing.md` | create | geometry, colours, timing, how to port |
| `/home/faycal/Documents/icm-template/.blocks/ghost-svg.py` | create | block `ghost-svg` |
| `/home/faycal/Documents/icm-template/.blocks/INDEX.md` | edit | index line |
| `/home/faycal/Documents/icm-template/icm/docs/mascot/assets/ghost-<mood>.svg` | create | 17 generated files |
| `/home/faycal/Documents/icm-template/AGENTS.md` | edit | `## Route by task`, one row |
| `/home/faycal/Documents/icm-template/icm/docs/CONTEXT.md` | edit | one row |
| `/home/faycal/Documents/icm-template/icm/docs/history.md` | edit | one line |

**Edit instructions**

1. Read `/home/faycal/perso/GhostAssist/android-app/app/src/main/java/com/ghostassist/app/companion/GhostVectorCanvas.kt`, `GhostThunderEffect.kt`, `GhostCompanionBrain.kt` (constants only) and `domain/GhostModels.kt`. They are the source of truth for shape, colours and the 13 existing moods: CALM, READ, HAPPY, SLEEP, BOO, UMBRELLA, POOF, POP, HELD, PEEK_KEYBOARD, THINKING, WORKING, LISTENING.
2. Add four new moods. SEARCHING: calm face, eyes sweep left and right over 1.6 s, three arcs above the head light up in turn. OFFLINE: half-closed eyes, small flat mouth, body at 55 % opacity, hem barely moves (amplitude 0.5). TALKING: mouth opens and closes between heights 2 and 8 every 0.18 s, two arcs leave the right side. CASTING: happy eyes, a small screen outline in front of the body that fills from left to right over 1.8 s.
3. `moods.md`: one table row per mood with the columns Mood, Meaning, Use it for, Never for, Face, Motion and period, Reduced motion (a still frame named exactly), Asset. Below: "One ghost per screen", "A ghost never delays content: show it only when waiting exceeds 300 ms", "Errors that lose data show text first, ghost second", and the difference between the companion (GhostAssist only) and the still mascot (every app).
4. `drawing.md`: the 64×64 view box, the body path formula `y(x, base) = base + sin(4.2 t + 0.2 x) · amplitude`, every colour with its role, eye, cheek, arm and mouth geometry, blink period 4.6 s, and a porting list for Compose, SVG with CSS, and Cairo.
5. `ghost-svg.py` (standard library only, params `--out DIR`, `--check`): draws every mood from one table into self-contained animated SVGs with CSS keyframes, no script, `role="img"`, a `<title>`, and `@media (prefers-reduced-motion: reduce)` that stops all motion. `--check` exits 1 when a file differs from the table or a row of `moods.md` has no file and the reverse. Prints one JSON object.
6. `14-mascot.md`: the ghost is part of every app's identity; use only moods listed in the pack; **a new mood or state is documented in `icm/docs/mascot/moods.md` of the template, with its asset, before or in the same change as the app that introduces it**; apps link to the pack and keep a list of where they show which mood; colours are the one exception to the monochrome rule of `13`.

**Do not touch**

- `icm/_rules/13-design-language.md` — unchanged; the exception is stated in `14`
- `/home/faycal/perso/GhostAssist/**` — read only

**Verification**

```bash
(cd /home/faycal/Documents/icm-template && python3 .blocks/ghost-svg.py --check --out icm/docs/mascot/assets)
(cd /home/faycal/Documents/icm-template && test "$(ls icm/docs/mascot/assets/ghost-*.svg | wc -l)" = 17 && python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py --require-clean-specs)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `ghost-svg.py` ~330 lines (cap 500), each SVG under 9 KB, rule under 60 lines, `CONTEXT.md` under 80.

**Context Sync and rollback**

- Sync: the pack itself.
- Rollback: `git -C /home/faycal/Documents/icm-template checkout -- .blocks/INDEX.md AGENTS.md icm/docs/CONTEXT.md icm/docs/history.md`, then delete the created files.

## Slice 4 — Ghost in the web viewer

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `icm/_rules/14-mascot.md` | create | GhostDesk's use of the mascot |
| `icm/_rules/00-invariants.md` | edit | the sentence "Rules run `00`–`12`" |
| `web/ghost.js` | create | `ghostSvg(mood)`, `setGhost(element, mood)`, `GHOST_MOODS` |
| `web/ghost.css` | create | `.gdGhost`, `.gdGhost[data-mood=…]` |
| `web/index.html` | edit | `.connectionBadge`, stylesheet list |
| `web/overlay.js` | edit | `showConnection` and its failed state |
| `web/surfaces.css` | edit | `.connectionBadge`, `.spinner` |
| `VERSION` | edit | `2.0.0` |
| `linux/CMakeLists.txt` | edit | `GHOSTDESK_VERSION` default |
| `android/app/build.gradle.kts` | edit | `versionName`, `versionCode = 14` |
| `tests/ghost.test.mjs` | create | mood list and markup |

Read only: `/home/faycal/Documents/icm-template/icm/docs/mascot/drawing.md` and `moods.md`.

**Edit instructions**

1. `icm/_rules/14-mascot.md`: moods are defined in the template (`/home/faycal/Documents/icm-template/icm/docs/mascot/moods.md`, and its GitHub address); repeat only the sentence that a new mood must be documented there first. Then a table "Where GhostDesk shows it": connecting = WORKING, reconnecting = SEARCHING, failed or offline = OFFLINE, no devices yet = SEARCHING, transfer done = HAPPY, update installing = WORKING, first start = POP then CALM, empty chat = CALM, talking = TALKING, listening = LISTENING, casting = CASTING, TV idle = SLEEP.
2. `ghost.js`: a pure module without imports. `GHOST_MOODS` is the array of the 17 names in lower case. `ghostSvg(mood)` returns inline SVG markup built from the geometry in the template's `drawing.md`; an unknown mood gives `calm`. `setGhost(element, mood)` replaces the content only when the mood changed and sets `data-mood` and `aria-hidden="true"`. Gradient ids get a counter, so two ghosts on one page do not clash.
3. In `index.html` replace `<div class="spinner"></div>` inside `.connectionBadge` by `<div class="gdGhost" id="connectionGhost"></div>` and load `/ghost.css` after `surfaces.css`. In `overlay.js` call `setGhost` with `working` while connecting, `searching` while reconnecting or updating, `offline` in the failed state. Hide `.alertIcon`: the title already says what is wrong.
4. `ghost.css`: size 72 px, 56 px below 420 px width; the badge loses its circle and border. Under `prefers-reduced-motion` no animation runs.
5. Raise the version to 2.0.0 in the three files. It stays there for the whole run (`icm/_rules/08-git-and-release.md` §2).
6. Test: all 17 moods give well-formed markup without `<script`, an unknown mood equals `calm`, two calls have different gradient ids.

**Do not touch**

- `web/icon.svg`, `web/icon-*.png` — the app icon stays
- `site/` — changed once, in slice 44

**Verification**

```bash
node --experimental-default-type=module --test tests/ghost.test.mjs tests/version.test.mjs tests/i18n.test.mjs
python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `ghost.js` ~230, `ghost.css` ~150, `overlay.js` stays at its present size ±5 (it carries a cap exception). `ghost.js` imports nothing.

**Context Sync and rollback**

- Sync: `web/CONTEXT.md` (one line), `icm/_rules/11-stack-adapters.md` web layers (`ghost.css`, `ghost.js`).
- Rollback: `git checkout -- icm/_rules/00-invariants.md web/index.html web/overlay.js web/surfaces.css VERSION linux/CMakeLists.txt android/app/build.gradle.kts`, then delete the created files.

## Slice 5 — Ghost in the Android app

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/ui/ghost/GhostMood.kt` | create | `enum class GhostMood` |
| `android/app/src/main/java/com/ghostdesk/android/ui/ghost/GhostCanvas.kt` | create | `GhostCanvas`, `ghostBodyPath` |
| `android/app/src/main/java/com/ghostdesk/android/ui/ghost/GhostFaces.kt` | create | faces and extras of each mood |
| `android/app/src/main/java/com/ghostdesk/android/ui/ghost/GhostState.kt` | create | `GhostState(mood, title, text, action)` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt` | edit | `EmptyHubState` |
| `android/app/src/main/java/com/ghostdesk/android/ui/account/AccountScreen.kt` | edit | header and busy state |
| `android/app/src/main/java/com/ghostdesk/android/ui/share/ShareTargetDialog.kt` | edit | the waiting state |
| `android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerActivity.kt` | edit | cover shown until the page has loaded |

Read only: `/home/faycal/Documents/icm-template/icm/docs/mascot/drawing.md` and `moods.md`.

**Edit instructions**

1. Port `GhostVectorCanvas.kt` of GhostAssist (`/home/faycal/perso/GhostAssist/android-app/app/src/main/java/com/ghostassist/app/companion/`): `GhostCanvas(mood: GhostMood, modifier: Modifier, animate: Boolean)`. Body, arms and body motion in `GhostCanvas.kt`; eyes, mouths, glasses, umbrella, ring, halo, letters and the four new moods in `GhostFaces.kt`. Leave out physics, overlays, dialogue and gaze tracking.
2. Time comes from `rememberInfiniteTransition`. When `Settings.Global.ANIMATOR_DURATION_SCALE` is 0, `animate` is false and the still frame of the template's `moods.md` is drawn.
3. `GhostState`: ghost of 112 dp, title, one line of text, optional button, centred, with one combined content description.
4. `EmptyHubState` uses `SEARCHING`, title "Looking for devices", text "Open GhostDesk on another device in this network. It appears here by itself." and keeps "Add manually"; the QR button stays until slice 8. `AccountScreen` shows `POP` then `CALM`, and `WORKING` while busy. `ShareTargetDialog` shows `SEARCHING`. `ViewerActivity` covers the WebView with `WORKING` until `onPageFinished`, and with `OFFLINE` plus "Try again" on a main-frame error.

**Do not touch**

- `android/app/src/main/res/drawable/ic_launcher.xml` — the icon stays
- `nearby/**` — no logic changes

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.NearbyScreensTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `GhostCanvas.kt` ~260, `GhostFaces.kt` ~300, `HubScreen.kt` ≤ 340, `ViewerActivity.kt` ≤ 498; put the cover into `ui/viewer/ViewerCover.kt` when it would pass 498. `ui/ghost` imports only Compose and `theme`.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md` (one line).
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt android/app/src/main/java/com/ghostdesk/android/ui/account/AccountScreen.kt android/app/src/main/java/com/ghostdesk/android/ui/share/ShareTargetDialog.kt android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerActivity.kt`, then delete the created files.

## Slice 6 — Ghost in the Linux panel

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/panel/tr_panel_ghost.h` | create | `tr_panel_ghost_mood_t`, `tr_panel_draw_ghost` |
| `linux/src/panel/tr_panel_ghost.c` | create | Cairo drawing |
| `linux/src/panel/tr_panel_view.h` | edit | `tr_gfx_t`: `curve_to`, `arc_negative` |
| `linux/src/panel/tr_panel_draw.c` | edit | the symbol table in `tr_panel_gfx_load` |
| `linux/src/panel/tr_panel_render.c` | edit | the empty list around line 336 |
| `linux/src/panel/tr_panel_update_sheet.c` | edit | the busy state |
| `linux/src/panel/tr_panel_runtime.c` | edit | redraw timer |
| `linux/CMakeLists.txt` | edit | the panel source list and `test_panel_*` targets that link `tr_panel_draw.c` |

Read only: `/home/faycal/Documents/icm-template/icm/docs/mascot/drawing.md` and `moods.md`.

**Edit instructions**

1. `void tr_panel_draw_ghost(const tr_gfx_t *g, cairo_t *cr, tr_panel_ghost_mood_t mood, double cx, double cy, double size, double t)`; moods `SEARCHING`, `WORKING`, `OFFLINE`, `HAPPY`. Geometry and colours from the template's `drawing.md`. A missing `curve_to` symbol makes the function return without drawing.
2. Empty list: ghost of 72 px above the present text; `SEARCHING` while `st->peers_scanning`, else `OFFLINE`. Update sheet: `WORKING` while installing, `HAPPY` when done.
3. Redraw at 20 frames per second only while a ghost is visible, the window is mapped and `gtk-enable-animations` is not off (`gsettings get org.gnome.desktop.interface enable-animations`, read once at start; a missing tool means on). Otherwise draw `t = 0` once.

**Do not touch**

- `tr_panel_layout.c` — the list keeps its size
- the tray icon

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_panel_nearby)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `tr_panel_ghost.c` ~260. Only `src/panel/` may call Cairo; the headless build must not contain the file.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md` (one line).
- Rollback: `git checkout -- linux/src/panel/tr_panel_view.h linux/src/panel/tr_panel_draw.c linux/src/panel/tr_panel_render.c linux/src/panel/tr_panel_update_sheet.c linux/src/panel/tr_panel_runtime.c linux/CMakeLists.txt`, then delete the created files.

## Slice 7 — Remove QR on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/cli_qr.c`, `linux/src/cli_qr.h` | delete | all |
| `linux/src/cli_link.c`, `linux/src/cli_link.h` | create | `gd_cli_resolve_link`, `gd_cli_print_link` |
| `linux/tests/test_cli_qr.c` | delete | all |
| `linux/tests/test_cli_link.c` | create | the four address cases of the old test |
| `linux/src/cli_commands.c`, `linux/src/cli_commands.h` | edit | `gd_cmd_qr` → `gd_cmd_link` |
| `linux/src/main.c` | edit | help text, `qr`, `link`, `--no-qr` |
| `linux/src/panel/tr_panel_state.c`, `linux/src/panel/tr_panel_state.h` | edit | `qr_*`, `direct_qr_*` fields and both encoders |
| `linux/src/panel/tr_panel_layout.c`, `linux/src/panel/tr_panel_view.h` | edit | `direct_qr`, `qr_badge`, `TR_QR_SIZE`, `TR_HIT_QR_BADGE`, `TR_HIT_DIRECT_QR` |
| `linux/src/panel/tr_panel_render.c`, `linux/src/panel/tr_panel_draw.c`, `linux/src/panel/tr_panel_events.c`, `linux/src/panel/tr_panel_actions.c` | edit | QR badge drawing and clicks |
| `linux/CMakeLists.txt`, `README.md`, `linux/README.md`, `linux/CONTEXT.md`, `shared/CONTEXT.md` | edit | sources, tests, texts |

**Edit instructions**

1. `cli_link.c`: keep the address choice of `gd_cli_resolve_qr_url` with one output instead of two: `bool gd_cli_resolve_link(const tr_jv_t *status_root, const char *preferred_ip, char *out, size_t cap)`. `gd_cli_print_link` prints `  Open in a browser: <link>` and, with a code, `  Code: <code>`.
2. `ghostdesk link [--port N]` prints that. `qr` does the same and first writes `QR codes were removed. This is the link:` to stderr. `up` and `status` print the link where the QR was. `--no-qr` is accepted and does nothing; it leaves the help text.
3. Panel: remove everything named QR. `share_h` becomes `67 + pad + 30 + 10 + 32 + pad` when the direct network is on. The address takes the full inner width up to 320; the code pill's right limit becomes the card's inner right edge. "Copy link" keeps its place.
4. Remove `MiniQr.c` from both Linux source lists. `shared/MiniQr.c` and its header stay: Windows uses them. Say so in `shared/CONTEXT.md`.

**Do not touch**

- `windows/**`, `shared/MiniQr.*`
- `/t/<token>` and `/T/<code>` routes — the share link needs them

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_cli_link|test_panel_nearby)$'
! grep -rniE "miniqr|qr_badge|direct_qr" linux/src linux/tests linux/CMakeLists.txt
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `cli_link.c` ~110. This slice touches more than ten files because the QR fields are shared by them; each edit is a removal.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md`, `shared/CONTEXT.md`, `README.md`.
- Rollback: `git checkout -- linux/src/cli_qr.c linux/src/cli_qr.h linux/tests/test_cli_qr.c linux/src/cli_commands.c linux/src/cli_commands.h linux/src/main.c linux/src/panel/tr_panel_state.c linux/src/panel/tr_panel_state.h linux/src/panel/tr_panel_layout.c linux/src/panel/tr_panel_view.h linux/src/panel/tr_panel_render.c linux/src/panel/tr_panel_draw.c linux/src/panel/tr_panel_events.c linux/src/panel/tr_panel_actions.c linux/CMakeLists.txt README.md linux/README.md linux/CONTEXT.md shared/CONTEXT.md`, then delete the created files.

## Slice 8 — Remove QR on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/ui/qr/QrScannerScreen.kt` | delete | all |
| `android/app/src/main/java/com/ghostdesk/android/AppNav.kt` | edit | `AppRoute.QR_SCANNER`, imports, `onScanQr` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt` | edit | `onScanQr`, floating button, `EmptyHubState` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubViewModel.kt` | edit | `handleQrPayload` → `openLink` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/AddEditMachineDialog.kt` | edit | texts, "Paste link" button |
| `android/app/src/main/java/com/ghostdesk/android/data/UrlParser.kt` | edit | comments |
| `android/app/build.gradle.kts`, `android/gradle/libs.versions.toml` | edit | remove ZXing |
| `android/app/src/main/AndroidManifest.xml` | edit | comment at `CAMERA` |

**Edit instructions**

1. Remove the scanner, its route and its button. The floating button becomes `Icons.Outlined.Add` with "Add by link" and opens `AddEditMachineDialog`; the same action leaves the top bar, so there is one way.
2. The dialog gets "Paste link": it reads the clipboard once on tap, fills the address, and takes the token out of `/t/<token>` or `/T/<code>` through `UrlParser`. An unusable text shows "This is not a GhostDesk link."
3. Remove the ZXing dependency. Keep CameraX and the `CAMERA` permission for slice 35; the manifest comment says that.

**Do not touch**

- `UrlParser` parsing rules — `UrlParserTest` must pass unchanged

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.UrlParserTest' :app:assembleDebug)
! grep -rniE "zxing|QrScanner|QR_SCANNER" android/app/src android/app/build.gradle.kts android/gradle/libs.versions.toml
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `AppNav.kt` ~285, `HubScreen.kt` ~325.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md`: drop `QrScannerScreen`.
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/ui/qr/QrScannerScreen.kt android/app/src/main/java/com/ghostdesk/android/AppNav.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/HubViewModel.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/AddEditMachineDialog.kt android/app/src/main/java/com/ghostdesk/android/data/UrlParser.kt android/app/build.gradle.kts android/gradle/libs.versions.toml android/app/src/main/AndroidManifest.xml`.

## Slice 9 — Service protocol document and parser

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `icm/docs/nearby-services.md` | create | the text of `## Contracts` of this plan |
| `linux/src/nearby/tr_nearby_wire_service.c` | create | parser and builder |
| `linux/src/nearby/tr_nearby_wire.h` | edit | `TR_NEARBY_MESSAGE_SERVICE`, `tr_nearby_service_open_t` |
| `linux/src/nearby/tr_nearby_wire.c` | edit | `tr_nearby_message_type`, the reason list |
| `tests/fixtures/nearby-services.json` | create | valid and invalid messages for C and Kotlin |
| `linux/tests/test_nearby_service_wire.c` | create | runs the fixture |
| `linux/CMakeLists.txt` | edit | source and test |
| `icm/docs/CONTEXT.md` | edit | one row |

**Edit instructions**

1. Copy `## Contracts` of `icm/specs/02-plan/output/master-plan.md`, all of C1 to C9, into `icm/docs/nearby-services.md` under the title "Nearby services — protocol". From then on that file is the truth; later slices read it.
2. `typedef struct { char service[16]; char name[64]; char device[8]; char form[8]; char user[TR_NEARBY_USER_CAP]; tr_jv_t *args; } tr_nearby_service_open_t;` with `bool tr_nearby_service_parse(const char *json, size_t len, tr_nearby_service_open_t *out)`, `void tr_nearby_service_free(...)`, `char *tr_nearby_service_build(const tr_nearby_service_open_t *open)`, `char *tr_nearby_service_accept(const char *args_json)`, `bool tr_nearby_service_accepted(const char *json, size_t len, tr_jv_t **args)`.
3. Unknown service names parse; the runtime refuses them with `unavailable`. `args` missing or not an object becomes an empty object. Name, device and user follow the rules of `connect`. Add the reasons `unpaired`, `off`, `full` and `permission` to the list that `tr_nearby_reply_parse` and `_build` accept.
4. Fixture: 6 valid opens (one per service, one with an unknown service), 8 invalid ones (wrong `v`, no name, name of 64 bytes, not UTF-8, `args` array, service with capitals, service of 17 bytes, 65 537 bytes given as a length), each with the expected result.

**Do not touch**

- `tr_nearby_receive.c` — the runtime follows in slice 10

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_nearby_service_wire|test_nearby_wire)$'
python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `tr_nearby_wire_service.c` ~150, `tr_nearby_wire.c` ≤ 305. The wire files know nothing of sockets.

**Context Sync and rollback**

- Sync: `icm/docs/nearby-services.md`, one row in `icm/_rules/11-stack-adapters.md` that links to it.
- Rollback: `git checkout -- linux/src/nearby/tr_nearby_wire.h linux/src/nearby/tr_nearby_wire.c linux/CMakeLists.txt icm/docs/CONTEXT.md`, then delete the created files.

## Slice 10 — Service channels on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/nearby/tr_nearby_channel.h` | create | public types and calls of C1 |
| `linux/src/nearby/tr_nearby_channel.c` | create | packets, queue, one thread per channel |
| `linux/src/nearby/tr_nearby_service.c` | create | asked and asking side, prompts |
| `linux/src/nearby/tr_nearby.h` | edit | `struct tr_nearby`: `services`, `channels`, `prompts`; declarations of the asked side |
| `linux/src/nearby/tr_nearby.c` | edit | start, stop |
| `linux/src/nearby/tr_nearby_receive.c` | edit | `handle()`, `conn_main()` |
| `linux/tests/test_nearby_channel.c` | create | two instances on loopback |
| `linux/CMakeLists.txt` | edit | sources and test |

Read only: `linux/src/nearby/tr_nearby_access.c`, `linux/src/nearby/tr_nearby_tls.h`.

**Edit instructions**

1. Types: `tr_nearby_relation_t { TR_NEARBY_STRANGER, TR_NEARBY_FRIEND, TR_NEARBY_OWN }`; `tr_nearby_service_ask_t { char id[33], name[64], user[64], type[8], form[8]; tr_nearby_relation_t relation; uint32_t addr; bool via_tailnet; const tr_jv_t *args; }`; `tr_nearby_verdict_t { TR_NEARBY_LET_IN, TR_NEARBY_ASK_OWNER, TR_NEARBY_TURN_AWAY }`; `tr_nearby_service_t { const char *name; verdict (*judge)(user, ask, const char **reason, char **answer_args); void (*on_open)(user, channel, ask, answer_args); void (*on_packet)(user, channel, uint8_t kind, const uint8_t *data, size_t len); void (*on_close)(user, channel, const char *reason); void *user; }`. Until slice 12 a paired device is OWN and every other one STRANGER.
2. Calls: `tr_nearby_service_add(n, service)` before `tr_nearby_start` returns to its caller's use, at most 8; `tr_nearby_channel_open(n, device_id, service, args_json, void *tag, char out_id[17], err, err_cap)`; `tr_nearby_channel_send(c, kind, data, len, bool droppable)`; `tr_nearby_channel_json(c, tr_jb_t *)`; `tr_nearby_channel_close(c, reason)`; `tr_nearby_channel_drop_device(n, id)`; `tr_nearby_prompts(n, out, cap)`; `tr_nearby_prompt_answer(n, prompt_id, accept)`. Channels are counted references: a callback may keep one with `tr_nearby_channel_ref` until `_unref`.
3. One thread owns the TLS object. It polls the socket and an eventfd; senders only append to the queue under the channel's lock. The queue holds at most 512 packets and 4 MiB: a droppable packet pushes out the oldest droppable one; when a packet that may not be dropped finds no room, the channel closes with `slow`.
4. `handle()`: a `service` message goes to `tr_nearby_service_asked(n, c, t, peer_id, addr, json, len, refusal)`. Order: refusal, parse, known service, `judge`, prompt (60 s, same guard strike as an access request, at most 3 waiting), then accept. After accepting, call `release_conn()` for the slot so that long channels do not count against the 8 connections; `conn_main` must not release it twice. At most 32 channels, 6 per device; otherwise `limit`.
5. Ping every 10 s, closed with `connection` after 30 s without any packet. TCP_NODELAY on. A packet longer than 262 144 bytes or of length 0 closes the channel with `invalid`. `tr_nearby_stop()` closes every channel and waits for the threads before it returns.
6. Test on loopback with two trust stores: let in, turned away with its reason, prompt accepted, refused and timed out (answer timeout 200 ms), 5 000 packets in order both ways, droppable overflow keeps the newest, closing from both sides at once, `drop_device` ends the channel within 1 s, stop with open channels leaves no thread.

**Do not touch**

- the paths of `offer`, `hello`, `pair`, `connect`, `unpair` — unchanged

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_nearby_channel|test_nearby_access|test_nearby)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `tr_nearby_channel.c` ~330, `tr_nearby_service.c` ~300, `tr_nearby_receive.c` ≤ 470, `tr_nearby.h` ≤ 480. `src/nearby/` must not include `src/host/`, `src/services/` or `src/panel/`.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md` (`src/nearby/` list).
- Rollback: `git checkout -- linux/src/nearby/tr_nearby.h linux/src/nearby/tr_nearby.c linux/src/nearby/tr_nearby_receive.c linux/CMakeLists.txt`, then delete the created files.

## Slice 11 — Service channels on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyWireService.kt` | create | `NearbyServiceOpen`, `NearbyPacket` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyChannel.kt` | create | `NearbyChannel` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyServices.kt` | create | `NearbyServiceHandler`, `NearbyServices`, `NearbyPrompt` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyReceive.kt` | edit | `Receiving.serve`, constructor |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt` | edit | `services`, `serve`, `stop`, `change` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyWire.kt` | edit | `reasons` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyGuard.kt` | edit | `Visit.close` releases once however often it is called |
| `android/app/src/sharedTest/java/com/ghostdesk/android/NearbyServiceWireTest.kt` | create | the fixture |
| `android/app/src/sharedTest/java/com/ghostdesk/android/NearbyChannelTest.kt` | create | two identities on loopback |

Read only: `icm/docs/nearby-services.md`; `linux/src/nearby/tr_nearby_channel.h`, `linux/src/nearby/tr_nearby_service.c`.

**Edit instructions**

1. `interface NearbyServiceHandler { val name: String; fun judge(ask: NearbyServiceAsk): NearbyVerdict; fun onOpen(channel: NearbyChannel, ask: NearbyServiceAsk); fun onPacket(channel, kind: Int, data: ByteArray); fun onClose(channel, reason: String) }` with `sealed interface NearbyVerdict { data class LetIn(val args: JsonObject); data object AskOwner; data class TurnAway(val reason: String) }`.
2. `NearbyChannel(link, peer, ticket)`: one reading and one writing thread; `send(kind, data, droppable)` never blocks; the queue, limits, ping and time limits are those of `icm/docs/nearby-services.md` C1. `StateFlow<Boolean>` `open`.
3. `NearbyServices`: `register`, `open(device, service, args, tag, onResult)`, `prompts: StateFlow<List<NearbyPrompt>>`, `answer(id, accept)`, `dropDevice(id)`, `closeAll()`. At most 32 channels, 6 per device.
4. In `Receiving.serve`, after the block for `pair`: `if (messageType(text) == "service") return services.asked(...)`, which releases the visit once the channel is open and blocks until the channel ends. In `NearbyHub.change` `busy` becomes true while a channel is open, so the service keeps the app alive.
5. Tests: every fixture entry gives the expected result; open, refuse, prompt, order of 2 000 packets, overflow, device dropped.

**Do not touch**

- `NearbyPairer`, `NearbyTransfer` — unchanged

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.NearbyServiceWireTest' --tests 'com.ghostdesk.android.NearbyChannelTest' --tests 'com.ghostdesk.android.NearbyTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `NearbyChannel.kt` ~230, `NearbyServices.kt` ~260, `NearbyHub.kt` ≤ 385, `NearbyReceive.kt` ≤ 285. `nearby/` imports nothing from `ui/`.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md` (`nearby/` list).
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/nearby/NearbyReceive.kt android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt android/app/src/main/java/com/ghostdesk/android/nearby/NearbyWire.kt android/app/src/main/java/com/ghostdesk/android/nearby/NearbyGuard.kt`, then delete the created files.

## Slice 12 — Friends on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/nearby/tr_nearby_friends.h`, `linux/src/nearby/tr_nearby_friends.c` | create | the store |
| `linux/src/nearby/tr_nearby_service.c` | edit | relation, the built-in service `friend` |
| `linux/src/nearby/tr_nearby_receive.c` | edit | `handle()`: the value of `hidden` |
| `linux/src/nearby/tr_nearby.c` | edit | `tr_nearby_welcomes`, open and close the store |
| `linux/src/nearby/tr_nearby.h` | edit | `tr_nearby_device_t.friend_`, calls below |
| `linux/src/nearby/tr_nearby_devices.c` | edit | fill `friend_` |
| `linux/tests/test_nearby_friends.c` | create | store and protocol |
| `linux/CMakeLists.txt` | edit | source and test |

Read only: `icm/docs/nearby-services.md`.

**Edit instructions**

1. Store: `nearby-friends.json` (0600, atomic) in the settings folder, at most 64: `{"v":1,"friends":[{"id","name","user","type","since","remote":false}]}`. A damaged file is set aside with `.damaged` and means no friends. `tr_nearby_friends_open/close/add/remove/find/list/set_remote`.
2. Service `friend`, C2 of `icm/docs/nearby-services.md`: `judge` gives ASK_OWNER to strangers, LET_IN to existing friends (their name is refreshed), TURN_AWAY `invalid` to own devices. Saved on the asked side when its owner accepts and on the asking side when `accept` arrives; the channel then closes. `op: "end"` removes the friendship on the receiving side without asking.
3. `tr_nearby_friend_ask(n, device_id, out_id, err, cap)`, `tr_nearby_friend_end(n, device_id)`, which also calls `tr_nearby_channel_drop_device`. Relation: OWN when paired, else FRIEND when stored, else STRANGER. Pairing or removing a device deletes its friendship.
4. `tr_nearby_welcomes()` also returns true for friends when `who` is `paired`, never when it is `nobody`. `tr_nearby_trusts()` stays as it is: friends get neither files nor control without asking.
5. Tests: ask, accept, both files hold the other id; refuse stores nothing; end removes it on both sides and closes a channel; a friend's file offer still waits for an answer; a friend's `connect` still waits; a damaged file; the 65th friend is refused.

**Do not touch**

- `tr_nearby_trust.c` and its files

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_nearby_friends|test_nearby_trust|test_nearby_access|test_nearby_channel)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `tr_nearby_friends.c` ~210, `tr_nearby_service.c` ≤ 400.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md` data section; the table "who may do what" of the spec goes into `icm/docs/nearby-services.md` C2.
- Rollback: `git checkout -- linux/src/nearby/tr_nearby_service.c linux/src/nearby/tr_nearby_receive.c linux/src/nearby/tr_nearby.c linux/src/nearby/tr_nearby.h linux/src/nearby/tr_nearby_devices.c linux/CMakeLists.txt`, then delete the created files.

## Slice 13 — Friends on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyFriends.kt` | create | store and service handler |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyServices.kt` | edit | relation |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyReceive.kt` | edit | the value of `closed` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt` | edit | `friends`, `addFriend`, `endFriend` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubDevices.kt` | edit | `HUB_FRIENDS`, `HubItem.friend` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt` | edit | `HubActions`, `CardMenu` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/StrangerSheet.kt` | edit | "Add friend" |
| `android/app/src/main/java/com/ghostdesk/android/ui/nearby/PromptDialog.kt` | create | one dialog for every `NearbyPrompt` |
| `android/app/src/main/java/com/ghostdesk/android/AppNav.kt` | edit | prompts, actions |
| `android/app/src/sharedTest/java/com/ghostdesk/android/NearbyFriendsTest.kt` | create | as on Linux |

Read only: `linux/src/nearby/tr_nearby_friends.c`.

**Edit instructions**

1. `friends.json` in `noBackupFilesDir/nearby`, the same fields and rules as the Linux store; `StateFlow<List<NearbyFriend>>`.
2. `hubGroups` gets the group "Friends" after "My devices"; a friend that is not nearby is listed as offline. `HubItem.friend` never sets `own`. Status text for a friend: "Friend".
3. `CardMenu` gets "Add friend" for strangers and "End friendship" for friends, the latter with a question.
4. `PromptDialog` uses `SafeDialog` (early and covered taps are ignored) and shows ghost `CALM`, name, username, device code and the sentence of the service: friend "wants to be friends", chat "wants to chat", remote "wants to control this device", speaker, microphone, webcam, cast. Buttons "Allow" and "Refuse"; chat has "Accept" and "Block". With the app in the background the prompt is a notification with both buttons, made in `NearbyNotifications`.

**Do not touch**

- `NearbyTrust.kt`, `NearbyPairer.kt`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.NearbyFriendsTest' --tests 'com.ghostdesk.android.HubDevicesTest' --tests 'com.ghostdesk.android.NearbyPromptTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `NearbyFriends.kt` ~190, `NearbyHub.kt` ≤ 420, `AppNav.kt` ≤ 330, `NearbyNotifications.kt` ≤ 300.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md`.
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/nearby/NearbyServices.kt android/app/src/main/java/com/ghostdesk/android/nearby/NearbyReceive.kt android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/HubDevices.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/StrangerSheet.kt android/app/src/main/java/com/ghostdesk/android/AppNav.kt`, then delete the created files.

## Slice 14 — Local hub API on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_services.h`, `linux/src/services/gd_services.c` | create | registry, version, waiting |
| `linux/src/host/tr_host_hub.c`, `linux/src/host/tr_host_hub.h` | create | tickets, cookie, routes of C3 |
| `linux/src/host/tr_host_http.c` | edit | two route lines |
| `linux/src/host/tr_host_internal.h` | edit | `struct tr_host`: `hub` |
| `linux/src/host/tr_host_nearby.c` | edit | start and stop of the services |
| `linux/src/host/tr_host_nearby_internal.h` | edit | `services` |
| `linux/src/nearby/tr_nearby_notify_access.c` | edit | notices for prompts |
| `linux/tests/test_host_hub.c` | create | access rules |
| `linux/CMakeLists.txt` | edit | sources and test |

**Edit instructions**

1. `gd_service_ops_t { const char *name; void (*state)(void *self, tr_jb_t *jb); int (*action)(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t err_cap); void (*stop)(void *self); }`. `gd_services_changed(s)` raises a version and wakes waiting requests. `action` returns the HTTP status.
2. Tickets: `POST /api/hub/ticket`, only when `tr_host_is_local_request()` is true and not on the direct listener; answers `{"ticket"}` of 64 hex digits, single use, 30 s, at most 8. `GET /hub/enter/<ticket>` answers 303 to `/hub/index.html` with `Set-Cookie: gd_hub=<64 hex>; HttpOnly; SameSite=Strict; Path=/api/hub`; at most 8 cookies, 12 h, memory only, compared with `tailhttp_const_time_eq`.
3. Every `/api/hub/*` request needs the local key or that cookie, a `Host` of `127.0.0.1:<port>` or `localhost:<port>`, a loopback peer, none of the headers `X-Forwarded-For`, `X-Forwarded-Host`, `Tailscale-User-Login`, and for POST an `Origin` equal to `http://<Host>`. Tailscale Serve reaches the host over loopback, so the headers matter. Everything else: 403.
4. `GET /api/hub/state?since=<version>` answers at once when the version differs, else after a change or 25 s. Body: `{"version","self":{"name","code"},"devices":[{"id","name","type","form","relation","online"}],"prompts":[…],"services":{"<name>":{…}}}`. At most 8 waiting requests; the ninth gets 503.
5. `POST /api/hub/prompt` `{"id","accept"}`; `POST /api/hub/friend` `{"id","op":"ask"|"end"|"remote","on"}`; `POST /api/hub/<service>/<action>`.
6. Tests: no key and no cookie 403; ticket works once; expired ticket 403; wrong Host 403; a forwarded header 403; wrong Origin 403; the direct listener 403; waiting returns after `gd_services_changed`.

**Do not touch**

- `/api/nearby*` — stays for the panel and the command line

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_host_hub|test_host_nearby|test_peers_auth)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `tr_host_hub.c` ~330, `gd_services.c` ~150, `tr_host_nearby.c` ≤ 395. `src/services/` may use `nearby`, `tr_json`, `util`, `tr_settings`, not `panel`.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md` (`src/services/`), `icm/_rules/11-stack-adapters.md` (routes).
- Rollback: `git checkout -- linux/src/host/tr_host_http.c linux/src/host/tr_host_internal.h linux/src/host/tr_host_nearby.c linux/src/host/tr_host_nearby_internal.h linux/src/nearby/tr_nearby_notify_access.c linux/CMakeLists.txt`, then delete the created files.

## Slice 15 — Local hub page and panel entry

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `web/hub/index.html`, `web/hub/hub.css` | create | the page |
| `web/hub/hub.js` | create | navigation, device list, prompts |
| `web/hub/hub-api.js` | create | `hubState(onState)`, `hubPost(path, body)` |
| `web/hub/hub-model.js` | create | pure functions: `sortDevices`, `deviceActions` |
| `web/i18n/*.json` | edit | `hub.*` keys in all locales |
| `linux/src/panel/tr_panel_view.h`, `linux/src/panel/tr_panel_rows_view.c` | edit | `TR_HIT_NEARBY_MORE`, the `⋯` button |
| `linux/src/panel/tr_panel_nearby.c` | edit | `tr_panel_nearby_click` |
| `tests/hub.test.mjs` | create | the model |
| `linux/tests/test_panel_rows.c` | edit | hit of the new button |

**Edit instructions**

1. Layout: device list on the left (from 900 px) or as first screen, the chosen device on the right with the tabs Remote, Chat, Folders, Sound & camera, Cast; Walkie-talkie has its own entry above the list. A tab whose slice is not done yet is not in the list `HUB_TABS`; each later slice adds its own line.
2. `#device=<id>` opens that device on its first tab, which is Remote once slice 20 is done. Prompts appear as a dialog on top, with buttons that ignore clicks for 500 ms. Names from other devices are set with `textContent` only.
3. `hub-api.js`: one waiting request at a time; after a network error wait 1, 2, 4, then 8 s and show ghost `offline`; after 403 show "Open this page again from the GhostDesk panel."
4. Panel: every nearby device row gets a 28 px `⋯` button right of the present button (whose place moves left by 36 px). A click posts `/api/hub/ticket` on a worker thread and opens `http://127.0.0.1:<port>/hub/enter/<ticket>#device=<id>` with `launch_peer_url`. On failure: toast "The page could not be opened."
5. Only tokens of `tokens.css`; touch targets of at least 44 px on coarse pointers; full keyboard use; `aria-live="polite"` for prompts.

**Do not touch**

- `web/index.html`, `web/app.js` — the viewer is a different page

**Verification**

```bash
node --experimental-default-type=module --test tests/hub.test.mjs tests/i18n.test.mjs
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_panel_nearby)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `hub.js` ~280, `hub.css` ~320, `tr_panel_rows_view.c` ≤ 375, `tr_panel_nearby.c` ≤ 470. `hub-model.js` imports nothing.

**Context Sync and rollback**

- Sync: `web/CONTEXT.md`, `icm/_rules/11-stack-adapters.md` web layers.
- Rollback: `git checkout -- web/i18n/*.json linux/src/panel/tr_panel_view.h linux/src/panel/tr_panel_rows_view.c linux/src/panel/tr_panel_nearby.c linux/tests/test_panel_rows.c`, then delete the created files.

## Slice 16 — Chat service on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_chat.h`, `linux/src/services/gd_chat.c` | create | service `chat` |
| `linux/src/services/gd_chat_store.h`, `linux/src/services/gd_chat_store.c` | create | history |
| `linux/src/services/gd_services.c` | edit | register |
| `linux/src/nearby/tr_nearby_notify_access.c` | edit | `tr_nearby_notify_text(n, title, body)` |
| `linux/tests/test_chat.c` | create | store and two peers |
| `linux/CMakeLists.txt` | edit | sources and test |

Read only: `icm/docs/nearby-services.md`; `linux/src/services/gd_services.h`, `linux/src/nearby/tr_nearby_channel.h`.

**Edit instructions**

1. Protocol C4. `judge`: OWN and FRIEND are let in; STRANGER asks, unless its id is in `accepted` or `blocked` of `chat.json`; blocked gives `hidden`. Accepting stores the id in `accepted`, "Block" in `blocked`.
2. Store: `<config>/chat/<device id>.jsonl` (folder 0700, files 0600), one JSON object per line `{"id","out","text","at","state"}`; the newest 1 000 are kept, trimmed when the file passes 1 200 lines, by writing a new file and renaming it. A broken line is skipped. The device id is checked to be 32 hex digits before it becomes a path.
3. Sending: the message is stored as `waiting`, then goes over an open channel or opens one. After `ack` it is `delivered`. Unsent ones are tried again when the device appears in the list or a channel opens, oldest first. A message id seen before is acknowledged again but not stored twice.
4. State: `{"threads":[{"id","name","unread","last":{…}}],"open":{"id","messages":[last 100]}}`. Actions: `open {id}`, `send {id,text}`, `read {id}`, `clear {id}` (deletes the file), `block {id}`, `unblock {id}`. Text is 1 to 4 000 code points; control characters except newline and tab become spaces.
5. A notification "<name>" with the first 120 characters, at most one per device every 3 s; none while the page shows that thread.
6. Tests: a message arrives and is acknowledged; the same id twice is stored once; offline then delivered; trimming; a bad line; text limits; blocked device; a path such as `../x` is refused.

**Do not touch**

- group chat, files and voice inside the chat

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_chat|test_nearby_channel)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `gd_chat.c` ~320, `gd_chat_store.c` ~220. Message text never goes to a log.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md` data section.
- Rollback: `git checkout -- linux/src/services/gd_services.c linux/src/nearby/tr_nearby_notify_access.c linux/CMakeLists.txt`, then delete the created files.

## Slice 17 — Chat page on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `web/hub/chat.js` | create | `mountChat(root, api)` |
| `web/hub/chat-model.js` | create | `groupByDay`, `linkParts`, `unreadTotal` |
| `web/hub/hub.css` | edit | `.chat*` |
| `web/hub/hub.js` | edit | `HUB_TABS`, unread badge |
| `web/i18n/*.json` | edit | `hub.chat.*` |
| `tests/hub-chat.test.mjs` | create | the model |

Read only: `web/hub/hub-api.js`, `web/tokens.css`.

**Edit instructions**

1. Bubbles right and left, day headings, state as text and icon (waiting, delivered), newest at the bottom; the view follows only when it was at the bottom. Enter sends, Shift+Enter makes a line. A counter appears from 3 800 characters.
2. `linkParts` splits `http://` and `https://` addresses; they become `<a rel="noreferrer noopener" target="_blank">` made by DOM calls, never `innerHTML`.
3. Empty thread: ghost `calm`, "Say hello to <name>." Offline: line "Sent when <name> is back." Menu: clear, block.

**Do not touch**

- `gd_chat.c`

**Verification**

```bash
node --experimental-default-type=module --test tests/hub-chat.test.mjs tests/i18n.test.mjs
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `chat.js` ~260, `hub.css` ≤ 440.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git checkout -- web/hub/hub.css web/hub/hub.js web/i18n/*.json`, then delete the created files.

## Slice 18 — Chat on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/chat/ChatStore.kt` | create | history |
| `android/app/src/main/java/com/ghostdesk/android/chat/ChatService.kt` | create | handler for `chat` |
| `android/app/src/main/java/com/ghostdesk/android/ui/chat/ChatListScreen.kt` | create | threads |
| `android/app/src/main/java/com/ghostdesk/android/ui/chat/ChatScreen.kt` | create | one thread |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt` | edit | menu "Chat" |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt` | edit | chat button with unread count in the top bar |
| `android/app/src/main/java/com/ghostdesk/android/AppNav.kt` | edit | `AppRoute`, back stack |
| `android/app/src/main/java/com/ghostdesk/android/AppRoutes.kt` | create | `FeatureRoutes` with `CHATS`, `CHAT` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyNotifications.kt` | edit | channel "Messages", direct reply |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt` | edit | register |
| `android/app/src/test/java/com/ghostdesk/android/ChatTest.kt` | create | as on Linux |

Read only: `icm/docs/nearby-services.md`; `linux/src/services/gd_chat.c`, `linux/tests/test_chat.c`.

**Edit instructions**

1. The same rules as slice 16: C4, 1 000 messages, retry, duplicates, limits, accept and block. Files in `noBackupFilesDir/chat/`.
2. Notification with `RemoteInput` "Reply" and `MessagingStyle`; on the lock screen only "New message" (`VISIBILITY_PRIVATE`).
3. `ChatScreen`: Compose list with `reverseLayout`, input bar above the keyboard (`imePadding`), links through `LinkAnnotation.Url`, long press copies. Empty: ghost `CALM`.
4. Move the route state of `AppNav` into a small back stack (`mutableStateListOf<AppRoute>`), with `BackHandler`, because later slices add screens.

**Do not touch**

- `ui/viewer/**`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.ChatTest' --tests 'com.ghostdesk.android.NearbyChannelTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `ChatService.kt` ~230, `ChatStore.kt` ~150, `ChatScreen.kt` ~280. `AppNav.kt` ≤ 340, `AppRoutes.kt` ~90: every later screen adds its route there.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md` (`chat/`).
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt android/app/src/main/java/com/ghostdesk/android/AppNav.kt android/app/src/main/java/com/ghostdesk/android/nearby/NearbyNotifications.kt android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt`, then delete the created files.

## Slice 19 — Remote target on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/input/tr_uinput_remote.h`, `linux/src/input/tr_uinput_remote.c` | create | virtual keyboard, media keys and mouse |
| `linux/src/services/gd_remote.h`, `linux/src/services/gd_remote.c` | create | service `remote`, both directions |
| `linux/src/services/gd_remote_wire.h`, `linux/src/services/gd_remote_wire.c` | create | packets of C5 |
| `linux/src/tr_input_keyboard.c` | edit | new `tr_input_lookup_char` |
| `linux/include/tr_input.h` | edit | its declaration |
| `linux/src/services/gd_services.c` | edit | register |
| `linux/tests/test_remote_wire.c` | create | packets and state |
| `tests/fixtures/remote-packets.json` | create | bytes for C, Kotlin and JS |
| `linux/CMakeLists.txt` | edit | sources and test |

Read only: `icm/docs/nearby-services.md`; `linux/src/input/tr_gamepad.c`, `linux/src/host/tr_host_media.c`; `linux/src/services/gd_services.h`, `linux/src/nearby/tr_nearby_channel.h`.

**Edit instructions**

1. `tr_uinput_remote`: one uinput device "GhostDesk Remote" with `EV_KEY` 1–248, `BTN_LEFT`, `BTN_RIGHT`, `BTN_MIDDLE`, `EV_REL` X, Y, `REL_WHEEL_HI_RES`, `REL_HWHEEL_HI_RES`. Calls: `create`, `key(code, down)`, `move(dx, dy)`, `button(i, down)`, `wheel(dx, dy)`, `release_all`, `destroy`. Copy the access check from `gd_gamepad_unavailable_reason()`.
2. Actions of C5 to key codes: up/down/left/right `KEY_UP…`, ok `KEY_ENTER`, back `KEY_BACK`, home `KEY_LEFTMETA` pressed and released, menu `KEY_COMPOSE`, vol+ `KEY_VOLUMEUP`, vol- `KEY_VOLUMEDOWN`, mute `KEY_MUTE`, play `KEY_PLAYPAUSE`, next `KEY_NEXTSONG`, prev `KEY_PREVIOUSSONG`, stop `KEY_STOPCD`, forward `KEY_FASTFORWARD`, rewind `KEY_REWIND`, power: ignored.
3. Text: for each code point `bool tr_input_lookup_char(tr_input_t *in, uint32_t cp, uint32_t *evdev, uint32_t *mods)` (locks, asks `tr_xkb_lookup_char`, false for another layout group); press modifiers, key, release. Characters without a key go through `tr_input_text()`; if that is impossible the sender gets `{"t":"untyped","count":n}`. At most 1 024 bytes per packet.
4. Gamepad packets `0x20`–`0x22` are given to `gd_gamepad_*` exactly as in `tr_host_media.c`, one pad per channel. Without an update for 1 s everything held is released.
5. `judge`: OWN let in; FRIEND let in when `remote` is on for it, else ASK_OWNER; STRANGER `unpaired`. Without `/dev/uinput`: `unavailable`, and the state says `missing` or `permission`. The desktop shows a notification "<name> controls this computer" with "Stop" on opening.
6. Sending side: `open {id}`, `events {id, packets:[base64…]}`, `close {id}`. Closing, a lost link, removal or `Stop` releases every key, button and pad within 1 s.
7. Tests: fixture bytes decode to the expected events; unknown kinds are ignored; wrong lengths close with `invalid`; release after silence with a fake clock and a fake device.

**Do not touch**

- `tr_host_media.c`, `tr_gamepad.c`

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_remote_wire|test_gamepad|test_input_xkb)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `gd_remote.c` ~300, `tr_uinput_remote.c` ~230, `gd_remote_wire.c` ~150.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md`; `icm/docs/nearby-services.md` if a key differs from C5.
- Rollback: `git checkout -- linux/src/tr_input_keyboard.c linux/include/tr_input.h linux/src/services/gd_services.c linux/CMakeLists.txt`, then delete the created files.

## Slice 20 — Remote page on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `web/hub/remote.js` | create | `mountRemote(root, api, device)` |
| `web/hub/remote-pad.js` | create | trackpad and typing |
| `web/hub/remote-wire.js` | create | packets of C5 |
| `web/hub/remote.css` | create | the look |
| `web/hub/hub.js` | edit | `HUB_TABS`, Remote first |
| `web/hub/index.html` | edit | stylesheet |
| `web/i18n/*.json` | edit | `hub.remote.*` |
| `tests/hub-remote.test.mjs` | create | fixture bytes, batching |

Read only: `web/hub/hub-api.js`, `web/tokens.css`.

**Edit instructions**

1. Four tabs: Remote (default), Trackpad, Keyboard, Gamepad. Remote: round directional pad with OK, row back/home/menu, volume column, row previous/play/next, all at least 48 px. Arrow keys, Enter, Esc, Space and M of the real keyboard work too.
2. Trackpad: pointer events; one finger or the mouse moves with speed 1.0 below 4 px and up to 2.5 above 24 px per event, tap is left click, two-finger tap right click, two fingers scroll, double tap and hold drags. "Capture mouse" uses pointer lock until Esc.
3. Keyboard: a text field that sends each insertion as text, and Backspace, Enter, Tab, arrows and shortcuts as keys. The field shows only what was typed here.
4. Gamepad: forwards a controller connected to this computer, using `gamepad-physical.js` and `gamepad-wire.js` unchanged; without one: ghost `calm` and "Connect a controller to this computer."
5. `remote-wire.js` collects packets for 16 ms, joins moves, and never has more than one request on its way. Leaving the tab or the window sends `close`.

**Do not touch**

- `web/gamepad*.js`

**Verification**

```bash
node --experimental-default-type=module --test tests/hub-remote.test.mjs tests/i18n.test.mjs
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `remote.js` ~240, `remote-pad.js` ~220, `remote-wire.js` ~150, `remote.css` ~240.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git checkout -- web/hub/hub.js web/hub/index.html web/i18n/*.json`, then delete the created files.

## Slice 21 — Remote, trackpad, keyboard on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/remote/RemoteWire.kt` | create | packets of C5, `RemoteAction` |
| `android/app/src/main/java/com/ghostdesk/android/remote/RemoteSender.kt` | create | `interface RemoteOutput`, network output |
| `android/app/src/main/java/com/ghostdesk/android/ui/remote/RemoteScreen.kt` | create | tabs |
| `android/app/src/main/java/com/ghostdesk/android/ui/remote/RemotePad.kt` | create | the remote |
| `android/app/src/main/java/com/ghostdesk/android/ui/remote/TrackpadPane.kt` | create | trackpad |
| `android/app/src/main/java/com/ghostdesk/android/ui/remote/TypingPane.kt` | create | keyboard |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt` | edit | "Remote control" as first menu entry |
| `android/app/src/main/java/com/ghostdesk/android/AppRoutes.kt` | edit | route `REMOTE` |
| `android/app/src/test/java/com/ghostdesk/android/RemoteWireTest.kt` | create | the fixture |

Read only: `web/hub/remote-pad.js`, `tests/fixtures/remote-packets.json`.

**Edit instructions**

1. `interface RemoteOutput { val state: StateFlow<RemoteState>; fun action(a: RemoteAction, down: Boolean); fun move(dx: Int, dy: Int); fun button(i: Int, down: Boolean); fun scroll(dx: Int, dy: Int); fun text(s: String); fun key(domCode: String, mods: Int, down: Boolean); fun gamepad(s: ControllerSnapshot?, type: Int); fun close() }`. The Bluetooth output of slice 24 implements it too.
2. The remote is laid out like that of a TV: directional ring with OK, back, home, menu, volume rocker, mute, previous, play/pause, next. Holding an arrow or volume repeats after 400 ms every 80 ms. A light vibration on each press through `ViewerHaptics`.
3. The phone's own volume keys send vol+ and vol- while the screen is open. Trackpad rules as in slice 20. Typing uses an invisible text field that sends the difference to the text before; Backspace on an empty field is sent as a key.
4. States: connecting = ghost `WORKING`; `off` or `permission` = what must be switched on there; `unavailable` on Linux = the command for `/dev/uinput`; lost = `OFFLINE` with "Try again". The screen stays on.
5. The menu entry is shown for own devices and friends, for computers, phones and TVs alike.

**Do not touch**

- `ui/viewer/**`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.RemoteWireTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- Each file ≤ 260 lines. `remote/` imports nothing from `ui/`, apart from `ControllerSnapshot`, which moves to `remote/ControllerSnapshot.kt` with its callers' imports updated.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md` (`remote/`).
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt android/app/src/main/java/com/ghostdesk/android/AppRoutes.kt`, then delete the created files.

## Slice 22 — Gamepad without a picture

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/ui/remote/GamepadPane.kt` | create | on-screen pad |
| `android/app/src/main/java/com/ghostdesk/android/ui/remote/GamepadParts.kt` | create | `Stick`, `PadButton`, `DPad`, `Trigger` |
| `android/app/src/main/java/com/ghostdesk/android/remote/GamepadState.kt` | create | pure state, 17-byte packet |
| `android/app/src/main/java/com/ghostdesk/android/ui/remote/RemoteScreen.kt` | edit | tab "Gamepad", landscape |
| `android/app/src/main/java/com/ghostdesk/android/MainActivity.kt` | edit | controller keys and motion while the pane is open |
| `android/app/src/test/java/com/ghostdesk/android/GamepadStateTest.kt` | create | bits, axes, packet |

Read only: `linux/src/input/tr_gamepad.h`, `tests/fixtures/remote-packets.json`.

**Edit instructions**

1. Landscape, full screen: left stick and directional pad, right stick and four face buttons, L1, L2, R1, R2, L3, R3, select, start, guide. Xbox and PlayStation labels; the choice is stored in `AppSettings.gamepadType` (default Xbox) and sent as `0x20`.
2. Several fingers at once through `awaitPointerEventScope`, each finger bound to the part where it started. Sticks report −32 768 to 32 767 with a dead zone of 8 %. At most 120 packets per second, and one every 250 ms while something is held.
3. A controller paired with the phone takes over at its first press: `dispatchKeyEvent` and `dispatchGenericMotionEvent` go to the existing `ControllerState` while the pane is open; the parts on the screen fade out.
4. Button bits, axis signs and the sequence number are those of `linux/src/input/tr_gamepad.h`; the test compares with `tests/fixtures/remote-packets.json`.

**Do not touch**

- `web/gamepad*.js`, `ViewerController.kt`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.GamepadStateTest' --tests 'com.ghostdesk.android.ControllerStateTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `GamepadPane.kt` ~280, `GamepadParts.kt` ~260, `GamepadState.kt` ~120.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/ui/remote/RemoteScreen.kt android/app/src/main/java/com/ghostdesk/android/MainActivity.kt`, then delete the created files.

## Slice 23 — Android as remote target

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/remote/RemoteTarget.kt` | create | handler for `remote` |
| `android/app/src/main/java/com/ghostdesk/android/remote/RemoteAccessibilityService.kt` | create | actions, gestures, text |
| `android/app/src/main/java/com/ghostdesk/android/remote/RemoteCursor.kt` | create | the pointer on the screen |
| `android/app/src/main/res/xml/remote_accessibility.xml` | create | service description |
| `android/app/src/main/res/values/strings.xml` | edit | its label and explanation |
| `android/app/src/main/AndroidManifest.xml` | edit | the service |
| `android/app/src/main/java/com/ghostdesk/android/ui/settings/SettingsSheet.kt` | edit | section "Remote control of this device" |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt` | edit | register |
| `android/app/src/test/java/com/ghostdesk/android/RemoteTargetTest.kt` | create | who may, and what needs the service |

Read only: `linux/src/services/gd_remote.c`.

**Edit instructions**

1. Without the service: volume and mute through `AudioManager.adjustStreamVolume(STREAM_MUSIC, …, FLAG_SHOW_UI)`, media keys through `dispatchMediaKeyEvent`. Other actions answer `{"t":"need","what":"accessibility"}` once per channel.
2. With it: back, home and recent apps by `performGlobalAction`; arrows and OK by `GLOBAL_ACTION_DPAD_*` from Android 13 on, before that by `focusSearch` on the focused node and `ACTION_CLICK`; text by `ACTION_SET_TEXT` on the focused field with the text inserted at the selection, never into a field whose `isPassword` is true unless the sender is an own device.
3. Trackpad: `RemoteCursor` shows a 24 dp pointer in a `TYPE_ACCESSIBILITY_OVERLAY` window that takes no touches; it hides after 3 s. Left click, drag and scroll become `dispatchGesture` strokes; right click is a long press.
4. The service listens to no events (`accessibilityEventTypes` empty), keeps nothing and logs nothing. It works only while an open `remote` channel exists.
5. `judge` as on Linux. While controlled, a notification "<name> controls this device" with "Stop". The settings section explains in two sentences what the service does, shows its state and opens Android's accessibility settings. Android 13 and later may block the switch for apps installed from a file: show the way "App info › ⋮ › Allow restricted settings".

**Do not touch**

- gamepad packets: answered once with `{"t":"need","what":"bluetooth"}`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.RemoteTargetTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `RemoteAccessibilityService.kt` ~300, `RemoteTarget.kt` ~180, `RemoteCursor.kt` ~120. `SettingsSheet.kt` would pass 400: put the section into `ui/settings/RemoteSettings.kt`.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md` invariants: what the service may do.
- Rollback: `git checkout -- android/app/src/main/res/values/strings.xml android/app/src/main/AndroidManifest.xml android/app/src/main/java/com/ghostdesk/android/ui/settings/SettingsSheet.kt android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt`, then delete the created files.

## Slice 24 — Phone as Bluetooth controller

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/remote/HidReports.kt` | create | descriptor and reports |
| `android/app/src/main/java/com/ghostdesk/android/remote/BluetoothRemote.kt` | create | `RemoteOutput` over `BluetoothHidDevice` |
| `android/app/src/main/java/com/ghostdesk/android/remote/HidKeymap.kt` | create | characters and codes to HID usages |
| `android/app/src/main/java/com/ghostdesk/android/ui/remote/BluetoothPane.kt` | create | choose, pair, connect |
| `android/app/src/main/java/com/ghostdesk/android/ui/remote/RemoteScreen.kt` | edit | switch "Wi-Fi" / "Bluetooth" |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt` | edit | entry "Bluetooth remote" in the top menu |
| `android/app/src/main/AndroidManifest.xml` | edit | Bluetooth permissions |
| `android/app/src/test/java/com/ghostdesk/android/HidReportsTest.kt` | create | report bytes |

**Edit instructions**

1. Descriptor with four reports: 1 keyboard (8 bytes), 2 mouse (3 buttons, 16-bit X and Y, wheel, horizontal wheel), 3 consumer control (one 16-bit usage), 4 gamepad (16 buttons, hat, X, Y, Z, Rz as 16 bit, accelerator and brake as 8 bit). Subclass `SUBCLASS1_COMBO`, name "GhostDesk Remote".
2. Consumer usages: vol+ 0xE9, vol- 0xEA, mute 0xE2, play/pause 0xCD, next 0xB5, previous 0xB6, stop 0xB7, forward 0xB3, rewind 0xB4, home 0x223, back 0x224, menu 0x40. Arrows and OK are keyboard usages.
3. Text over Bluetooth: `HidKeymap` for the US layout; for other characters the pane says "This character needs the Wi-Fi remote." The other device decides the layout, so the pane notes that.
4. Register with `BluetoothHidDevice.registerApp` only while the screen is open; list bonded devices, offer "Make visible" (`ACTION_REQUEST_DISCOVERABLE`, 120 s), connect on tap, `unregisterApp` on leaving. Every report is sent empty before that, so nothing stays pressed.
5. Permissions: `BLUETOOTH_CONNECT` and `BLUETOOTH_ADVERTISE` from Android 12 on, asked for when the pane opens; `BLUETOOTH` and `BLUETOOTH_ADMIN` with `maxSdkVersion="30"`. `uses-feature android.hardware.bluetooth required="false"`.
6. Before Android 9, without Bluetooth, or when no profile proxy arrives within 5 s: "This phone cannot act as a Bluetooth controller. Its maker switched that off."
7. When the target of the gamepad tab is an Android device, the tab opens with Bluetooth chosen.

**Do not touch**

- Bluetooth as target or for data

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.HidReportsTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `BluetoothRemote.kt` ~260, `HidReports.kt` ~200, `HidKeymap.kt` ~160.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md`; `icm/_rules/11-stack-adapters.md` (report ids).
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/ui/remote/RemoteScreen.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt android/app/src/main/AndroidManifest.xml`, then delete the created files.

## Slice 25 — Sound input and output on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_audio_io.h`, `linux/src/services/gd_audio_io.c` | create | PipeWire streams |
| `linux/src/services/gd_jitter.h`, `linux/src/services/gd_jitter.c` | create | pure jitter buffer |
| `linux/tests/test_jitter.c` | create | the buffer |
| `linux/CMakeLists.txt` | edit | sources and test |

Read only: `linux/src/services/gd_services.h`, `linux/src/nearby/tr_nearby_channel.h`.

**Edit instructions**

1. `gd_audio_open(const gd_audio_config_t *cfg)` with `kind` one of `GD_AUDIO_PLAY` (default output), `GD_AUDIO_RECORD` (default microphone), `GD_AUDIO_SINK` (virtual output "GhostDesk: <name>", `media.class=Audio/Sink`, gives what apps play into it), `GD_AUDIO_SOURCE` (virtual microphone, `media.class=Audio/Source`), and `rate`, `channels`, `label`, `on_samples`, `user`. S16LE only; PipeWire converts. `gd_audio_write(a, samples, frames)`, `gd_audio_level(a)` (peak 0–100), `gd_audio_close(a)`.
2. `gd_jitter`: `push(seq, samples)`, `pull(out)` for 20 ms; starts at 60 ms, grows to 200 ms after two gaps within 5 s, shrinks by 20 ms after 10 s without one; a missing block repeats the last one at half volume once, then silence; late and double blocks are dropped; sequence numbers wrap at 65 536.
3. One `pw_thread_loop` for all streams, made at first use. Without PipeWire at build or run time `gd_audio_open` returns NULL and the feature reports `unavailable`.
4. Tests: order, loss, late, double, wrap, growth and shrinking with a fake clock.

**Do not touch**

- `tr_audio_pipewire.c` — the viewer's sound stays apart

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_jitter)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `gd_audio_io.c` ~320, `gd_jitter.c` ~140.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git checkout -- linux/CMakeLists.txt`, then delete the created files.

## Slice 26 — Walkie-talkie service on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_walkie.h`, `linux/src/services/gd_walkie.c` | create | service `walkie`, state, actions |
| `linux/src/services/gd_walkie_room.h`, `linux/src/services/gd_walkie_room.c` | create | pure rules of a channel |
| `linux/src/services/gd_walkie_sound.c` | create | recording, playing, tones |
| `linux/src/services/gd_services.c` | edit | register |
| `linux/tests/test_walkie_room.c` | create | the rules |
| `linux/tests/test_walkie.c` | create | three peers on loopback |
| `linux/CMakeLists.txt` | edit | sources and tests |

Read only: `icm/docs/nearby-services.md`; `linux/src/services/gd_services.h`, `linux/src/nearby/tr_nearby_channel.h`.

**Edit instructions**

1. Protocol C6. `gd_walkie_room` holds up to 16 members and the floor without threads or sockets: `join`, `leave`, `ask_floor(member, now)`, `release`, `tick(now)`; the first request wins, a talk ends after 60 s or 1 s without sound, then that member waits 1 s.
2. `walkie.json`: `{"on":false,"callsign":""}`; the callsign is 1 to 16 code points and falls back to the device name. While off, every request gets `off`, and the device appears nowhere.
3. The owner of a channel forwards each `0x30` packet of the speaker to all other members as droppable. Sound of anybody who has not the floor is thrown away there. The recording stream opens when the button goes down and closes when it goes up: nothing is recorded in between.
4. `judge`: `status` and `join` for OWN and FRIEND while on; STRANGER `unpaired`; 17th member `full`. `invite` asks the owner of the device with "invites you to channel <name>".
5. Invitations by a member go to the channel's owner, which calls the device if it lists it as own or friend, else answers `unpaired`. A member that joined by invitation and is no friend of the inviter is not told other members' device codes.
6. Actions: `on`, `callsign`, `create {name}`, `join {device, channel}`, `leave`, `talk {on}`, `invite {device}`, `kick {member}` (owner only), `scan`. State: own channel, members with callsign, who speaks, level, channels found. Looking asks each own device and friend that is online, every 10 s and only while the page is open.
7. Tones, made in code: go ahead (two short 1 200 Hz), over (one 800 Hz), refused (300 Hz, 200 ms), all at 20 % volume.
8. Tests: two ask at once and one gets it; 60 s limit; owner leaves and all get `ended`; off while joined leaves; sound without the floor reaches nobody; the 17th; an ended friendship removes the member within 1 s.

**Do not touch**

- recording or storing of voice — never

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_walkie_room|test_walkie)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `gd_walkie.c` ~380, `gd_walkie_room.c` ~200, `gd_walkie_sound.c` ~160.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md`.
- Rollback: `git checkout -- linux/src/services/gd_services.c linux/CMakeLists.txt`, then delete the created files.

## Slice 27 — Walkie-talkie page on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `web/hub/walkie.js` | create | `mountWalkie(root, api)` |
| `web/hub/walkie-model.js` | create | `radioState`, `holdToTalk` |
| `web/hub/walkie.css` | create | the look |
| `web/hub/hub.js`, `web/hub/index.html` | edit | entry above the list |
| `web/i18n/*.json` | edit | `hub.walkie.*` |
| `tests/hub-walkie.test.mjs` | create | the model |

Read only: `web/hub/hub-api.js`, `web/tokens.css`.

**Edit instructions**

1. Look: matte olive `#2B3026` panel with `#3C4433` edges on the usual canvas, stencil-like labels (system condensed font, capitals, spacing 0.12em), four corner screws drawn with CSS, a hatched strip, an amber `#D9A85B` readout with channel name, callsign and member count. No gradient, glow or shadow. These colours are new tokens `--radio-*` in `walkie.css` only.
2. The push-to-talk key is 168 px, round, ringed. Hold with mouse, finger or Space. Released, cancelled, focus lost or page hidden ends the talk. States: ready, asking, on air (red ring, ghost `talking`, time left from 60 s), receiving (ghost `listening`, callsign, level bars), channel busy.
3. Main switch "Walkie-talkie" on top. Off: ghost `sleep`, one sentence, nothing else. On: channels in reach with owner and count, "Open a channel", and inside a channel the members, "Invite" with own devices and friends, "Leave".
4. The state is also said in words for screen readers; the key has `aria-pressed`. Contrast of every text at least 4.5:1.

**Do not touch**

- the sound itself — it runs in the host, the page asks for no microphone

**Verification**

```bash
node --experimental-default-type=module --test tests/hub-walkie.test.mjs tests/i18n.test.mjs
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `walkie.js` ~280, `walkie.css` ~280, `walkie-model.js` ~110.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git checkout -- web/hub/hub.js web/hub/index.html web/i18n/*.json`, then delete the created files.

## Slice 28 — Walkie-talkie service on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/walkie/WalkieRoom.kt` | create | pure rules |
| `android/app/src/main/java/com/ghostdesk/android/walkie/WalkieService.kt` | create | handler, state, actions |
| `android/app/src/main/java/com/ghostdesk/android/walkie/WalkieSound.kt` | create | `AudioRecord`, `AudioTrack`, tones |
| `android/app/src/main/java/com/ghostdesk/android/walkie/JitterBuffer.kt` | create | as on Linux |
| `android/app/src/main/java/com/ghostdesk/android/data/Models.kt` | edit | `walkieOn`, `callsign` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt` | edit | register |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyNeeds.kt` | edit | `walkie` keeps the service running |
| `android/app/src/main/AndroidManifest.xml` | edit | `RECORD_AUDIO`, `MODIFY_AUDIO_SETTINGS` |
| `android/app/src/test/java/com/ghostdesk/android/WalkieTest.kt` | create | room, jitter, service |

Read only: `icm/docs/nearby-services.md`; `linux/src/services/gd_walkie_room.c`, `linux/tests/test_walkie_room.c`, `linux/src/services/gd_jitter.c`.

**Edit instructions**

1. C6 with the same rules and limits as slice 26; the tests repeat its room cases.
2. Recording: `VOICE_COMMUNICATION`, 16 kHz mono, echo cancelling and noise reduction where available, only while the key is held and the app is on screen. Playing: `USAGE_VOICE_COMMUNICATION` to the loudspeaker, or a connected headset; ask for `AUDIOFOCUS_GAIN_TRANSIENT_MAY_DUCK` during a talk.
3. During a phone call (`AudioManager.mode` is `IN_CALL` or `IN_COMMUNICATION` by another app) nothing plays and talking is refused with "Not during a call."
4. The microphone permission is asked for at the first press. Refused: the channel works for listening only, and the key says so. No microphone (TV): the same.
5. With the app in the background voice still plays while the walkie-talkie is on; the service notification says "Walkie-talkie: channel <name>" with "Leave" and "Turn off".

**Do not touch**

- `ui/**`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.WalkieTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `WalkieService.kt` ~340, `WalkieSound.kt` ~230, `WalkieRoom.kt` ~150, `JitterBuffer.kt` ~110.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md` (`walkie/`).
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/data/Models.kt android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt android/app/src/main/java/com/ghostdesk/android/nearby/NearbyNeeds.kt android/app/src/main/AndroidManifest.xml`, then delete the created files.

## Slice 29 — Walkie-talkie screen on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/ui/walkie/WalkieScreen.kt` | create | the screen |
| `android/app/src/main/java/com/ghostdesk/android/ui/walkie/WalkieParts.kt` | create | `TalkKey`, `Readout`, `LevelBars`, `StencilText` |
| `android/app/src/main/java/com/ghostdesk/android/theme/RadioTokens.kt` | create | the olive colours, dark and light |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt` | edit | entry with state |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt` | edit | radio mark on devices that are on |
| `android/app/src/main/java/com/ghostdesk/android/AppRoutes.kt` | edit | route `WALKIE` |

Read only: `web/hub/walkie.js`, `web/hub/walkie.css`.

**Edit instructions**

1. The same look and states as slice 27, in Compose, with `RadioTokens` as the only place of new colours. The key is 200 dp and sits in the thumb's reach; a strong vibration when the floor is granted, a double one when refused.
2. Holding is a press gesture that ends on release, cancel, `ON_PAUSE` and loss of window focus. The volume-down key also works as the key while the screen is open, when "Volume key talks" is on (default off).
3. The hub shows a line "Walkie-talkie · off" or "· channel <name>, <n> on air" that opens the screen. With TalkBack a double tap starts and a second one ends the talk, as holding is not possible there.

**Do not touch**

- `walkie/**`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.WalkieTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `WalkieScreen.kt` ~300, `WalkieParts.kt` ~260. `HubScreen.kt` ≤ 400: the entry lives in `ui/walkie/WalkieParts.kt`.

**Context Sync and rollback**

- Sync: `icm/_rules/14-mascot.md` table.
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/ui/hub/HubScreen.kt android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt android/app/src/main/java/com/ghostdesk/android/AppRoutes.kt`, then delete the created files.

## Slice 30 — Shared folders on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_share.h`, `linux/src/services/gd_share.c` | create | service `folder`, both directions |
| `linux/src/services/gd_share_fs.h`, `linux/src/services/gd_share_fs.c` | create | safe file access |
| `linux/src/services/gd_share_store.h`, `linux/src/services/gd_share_store.c` | create | `shares.json` |
| `linux/src/services/gd_services.c` | edit | register |
| `linux/tests/test_share_fs.c` | create | escapes and levels |
| `linux/tests/test_share.c` | create | two peers |
| `linux/CMakeLists.txt` | edit | sources and tests |

Read only: `icm/docs/nearby-services.md`; `linux/src/nearby/tr_nearby_receive.c`, `linux/src/transfer/tr_transfer.h`; `linux/src/services/gd_services.h`, `linux/src/nearby/tr_nearby_channel.h`.

**Edit instructions**

1. Protocol C7. `shares.json` (0600): `{"v":1,"shares":[{"id":16 hex,"name","path","level":"read"|"add"|"full","devices":[ids]}]}`, at most 32. A damaged file is set aside and shares nothing. Refuse to share `/`, the home folder itself, the settings folder, `~/.ssh`, `~/.gnupg` and anything inside or above those.
2. `gd_share_fs`: every path is relative, at most 1 024 bytes and 32 parts, without empty parts, `.`, `..` or control characters. Opened with `openat2(root_fd, path, RESOLVE_BENEATH | RESOLVE_NO_MAGICLINKS | RESOLVE_NO_SYMLINKS)`; when the kernel says `ENOSYS`, each part is opened with `O_NOFOLLOW`. Only ordinary files and folders; others are left out of lists.
3. Levels are checked on the sharing side at each request. `read`: list, get. `add`: also put and mkdir; an existing name becomes `name (2).ext`, up to 99. `full`: also replace, rename, delete. A folder is deleted only when empty, unless `recursive` is true, then at most 10 000 entries. Not allowed: `permission`.
4. Uploads go to `.ghostdesk-<16 hex>.part` in the same folder (hidden from lists), then `renameat2` with `RENAME_NOREPLACE` for `add`. Broken off: removed; leftovers older than a day are removed at start. Free space as in `tr_nearby_receive.c`: 64 MiB must remain.
5. `judge`: OWN and FRIEND let in; the answer lists only the shares that name this device, none is no error. STRANGER `unpaired`. Unticking a device, changing a level or removing a share applies to the next request; a running transfer of a share taken away ends within 1 s.
6. Actions here: `add {path,name,level}`, `edit {id,…}`, `remove {id}`, `pick` (folder choice through `kdialog --getexistingdirectory` or `zenity --file-selection --directory`, else `unavailable`). As visitor: `browse {device}`, `list {share,path}`, `get {share,path}` (to Downloads through `tr_transfer`, ordinary naming), `put {share,path,files}`, `rename`, `mkdir`, `delete`, `cancel`.
7. Tests: `..`, absolute paths, a link inside to `/etc/passwd`, a link swapped in during the access, a FIFO, names with newline, each level against each request, upload broken off, name clash, 10 001 entries, a device that is not ticked sees nothing.

**Do not touch**

- following links, keeping folders in sync

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_share_fs|test_share)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `gd_share.c` ~430, `gd_share_fs.c` ~330, `gd_share_store.c` ~220.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md` data and invariants.
- Rollback: `git checkout -- linux/src/services/gd_services.c linux/CMakeLists.txt`, then delete the created files.

## Slice 31 — Shared folders page on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `web/hub/folders.js` | create | visitor: `mountFolders` |
| `web/hub/shares.js` | create | owner: `mountShares` |
| `web/hub/folders-model.js` | create | `sortEntries`, `joinPath`, `allowedActions` |
| `web/hub/hub.js` | edit | tab, entry "Shared by me" |
| `web/hub/hub.css` | edit | `.files*` |
| `web/i18n/*.json` | edit | `hub.folders.*` |
| `tests/hub-folders.test.mjs` | create | the model |

Read only: `web/hub/hub-api.js`, `web/tokens.css`.

**Edit instructions**

1. Visitor: shares as cards with their level in words; then a list with name, size, date, folders first, path as breadcrumb. Actions appear only when the level allows them. Files dropped on the list are refused by browsers without a path, so "Upload" opens the host's file chooser.
2. Owner: list of shares, "Share a folder", level as three options with one sentence each, devices as switches (own devices and friends), "Nobody can see this yet" while none is ticked.
3. Delete asks and names what goes; more than one file or a folder needs a second tick. Progress of transfers from the state. Empty folder: ghost `calm`; loading over 300 ms: `searching`.

**Do not touch**

- editing or previewing files

**Verification**

```bash
node --experimental-default-type=module --test tests/hub-folders.test.mjs tests/i18n.test.mjs
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `folders.js` ~280, `shares.js` ~230. `hub.css` would pass 500: the rules go into the new `web/hub/files.css` when it would exceed 480.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git checkout -- web/hub/hub.js web/hub/hub.css web/i18n/*.json`, then delete the created files.

## Slice 32 — Shared folders engine on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/folders/ShareStore.kt` | create | `shares.json` |
| `android/app/src/main/java/com/ghostdesk/android/folders/ShareTree.kt` | create | access through `DocumentsContract` |
| `android/app/src/main/java/com/ghostdesk/android/folders/FolderHost.kt` | create | handler for `folder` |
| `android/app/src/main/java/com/ghostdesk/android/folders/FolderVisit.kt` | create | visiting another device |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt` | edit | register |
| `android/app/src/test/java/com/ghostdesk/android/FolderTest.kt` | create | paths, levels, both sides with a fake tree |

Read only: `linux/src/services/gd_share_fs.c`, `linux/tests/test_share_fs.c`.

**Edit instructions**

1. A folder is chosen with `ACTION_OPEN_DOCUMENT_TREE` and kept with `takePersistableUriPermission`; Android itself then forbids anything outside. `interface ShareTree { list, open, create, rename, delete, mkdir, freeBytes }` lets the test use a plain folder.
2. The rules for paths, levels, limits, naming and unfinished uploads are those of slice 30. Document ids are never sent; every part of a path is looked up by name from the root. Two entries of one name: the first counts.
3. A permission withdrawn by Android marks the share "Not available any more" and it is left out of lists.
4. `FolderVisit`: `StateFlow` of shares, entries and one running transfer; downloads go to Downloads through the existing `NearbyStorage`.

**Do not touch**

- `NearbyStorage.kt` — used, not changed

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.FolderTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `FolderHost.kt` ~320, `ShareTree.kt` ~230, `FolderVisit.kt` ~260, `ShareStore.kt` ~130.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md` (`folders/`).
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt`, then delete the created files.

## Slice 33 — Shared folders screens on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/ui/folders/FolderScreen.kt` | create | visitor |
| `android/app/src/main/java/com/ghostdesk/android/ui/folders/SharesScreen.kt` | create | owner |
| `android/app/src/main/java/com/ghostdesk/android/ui/folders/FolderParts.kt` | create | rows, level choice, device switches |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt` | edit | menu "Shared folders" |
| `android/app/src/main/java/com/ghostdesk/android/ui/settings/SettingsSheet.kt` | edit | entry "Folders I share" |
| `android/app/src/main/java/com/ghostdesk/android/AppRoutes.kt` | edit | two routes |

Read only: `web/hub/folders.js`, `web/hub/shares.js`.

**Edit instructions**

1. The same content, words and questions as slice 31. Upload uses `OpenMultipleDocuments`; a finished download offers "Open".
2. Back goes up one folder, then leaves. Long press selects several entries for download or, when allowed, delete.

**Do not touch**

- `folders/**`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.FolderTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `FolderScreen.kt` ~320, `SharesScreen.kt` ~260, `FolderParts.kt` ~200.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git checkout -- android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt android/app/src/main/java/com/ghostdesk/android/ui/settings/SettingsSheet.kt android/app/src/main/java/com/ghostdesk/android/AppRoutes.kt`, then delete the created files.

## Slice 34 — Speaker, microphone, webcam on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_av.h`, `linux/src/services/gd_av.c` | create | service `av`, both directions |
| `linux/src/services/gd_vcam.h`, `linux/src/services/gd_vcam.c` | create | virtual webcam |
| `linux/src/services/gd_services.c` | edit | register |
| `linux/tests/test_av.c` | create | rules and frames |
| `linux/CMakeLists.txt` | edit | sources and test |

Read only: `icm/docs/nearby-services.md`; `linux/src/services/gd_services.h`, `linux/src/nearby/tr_nearby_channel.h`.

**Edit instructions**

1. Protocol C8. Modes with this computer as user: `speaker` (a virtual output "GhostDesk: <name>"; what apps play into it goes to the other device), `mic` (its microphone appears here as input "GhostDesk: <name>"), `camera` (its camera appears here as webcam). As giver: `speaker` plays what arrives through `gd_jitter` and `GD_AUDIO_PLAY`; `mic` and `camera` of a computer are refused with `unavailable`.
2. Option "Send all sound there" makes the virtual output the default through the PipeWire metadata `default.configured.audio.sink` and puts the old one back at the end, also after a crash: the old name is kept in `av-restore.json` and restored at start.
3. `gd_vcam`: a PipeWire stream `media.class=Video/Source`, format MJPG, 1280×720 or 640×480 at up to 30 frames, and in addition the first free `/dev/video*` whose driver is `v4l2 loopback`, opened for writing with `V4L2_PIX_FMT_MJPEG`. A JPEG is checked before use: begins with FF D8, ends with FF D9, at most 1 MiB, size in SOF equal to the agreed one; others are dropped.
4. `judge`: see the table in C2; one user per microphone and camera at a time, else `busy`. A notification shows while sound of others plays here, with "Stop".
5. Tests: table of who may; a bad JPEG; second user `busy`; restoring the default output with a fake `pw-metadata`; volume and mute messages.

**Do not touch**

- echo cancelling, webcam of the computer for others

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_av|test_jitter)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `gd_av.c` ~360, `gd_vcam.c` ~280.

**Context Sync and rollback**

- Sync: `linux/README.md`: how to install `v4l2loopback` for apps without PipeWire cameras.
- Rollback: `git checkout -- linux/src/services/gd_services.c linux/CMakeLists.txt`, then delete the created files.

## Slice 35 — Speaker, microphone, webcam on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/av/AvService.kt` | create | handler for `av`, both directions |
| `android/app/src/main/java/com/ghostdesk/android/av/AvCamera.kt` | create | CameraX to JPEG |
| `android/app/src/main/java/com/ghostdesk/android/av/AvAudio.kt` | create | play, microphone, sound of this phone |
| `android/app/src/main/java/com/ghostdesk/android/av/AvForegroundService.kt` | create | types camera, microphone, mediaProjection, mediaPlayback |
| `android/app/src/main/java/com/ghostdesk/android/av/ConsentActivity.kt` | create | question and permissions |
| `android/app/src/main/AndroidManifest.xml` | edit | service, activity, foreground permissions |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt` | edit | register |
| `android/app/src/test/java/com/ghostdesk/android/AvTest.kt` | create | rules and state |

**Edit instructions**

1. As giver: `speaker` plays through `AudioTrack` with `USAGE_MEDIA` and the jitter buffer; `mic` sends `AudioRecord` 48 kHz mono; `camera` sends JPEG from `ImageAnalysis` (`YUV_420_888` to JPEG at quality 80, newest frame only) at 1280×720 and up to 30 frames.
2. Microphone and camera ask each time on this phone, also for own devices. The answer is given in `ConsentActivity`, on screen, because Android starts camera and microphone only from there. While in use: notification "<name> uses this camera" with "Stop", and Android's own green dot.
3. As user: "Play this phone's sound there" with `MediaProjection` and `AudioPlaybackCaptureConfiguration` from Android 10 on; before that the entry is not shown. Android asks by itself each time. This phone's own output is muted if "Only there" is on.
4. The phone keeps awake while it is a camera; at 45 °C battery temperature it drops to 640×480 at 15 frames and says so.
5. Camera messages: `facing` front or back, `size`, `torch`. Without that hardware the choice is not offered (`PackageManager.FEATURE_CAMERA_ANY`, `FEATURE_MICROPHONE`).

**Do not touch**

- virtual devices on Android — not possible

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.AvTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `AvService.kt` ~320, `AvCamera.kt` ~200, `AvAudio.kt` ~240, `ConsentActivity.kt` ~170, `AvForegroundService.kt` ~140.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md` (`av/`).
- Rollback: `git checkout -- android/app/src/main/AndroidManifest.xml android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt`, then delete the created files.

## Slice 36 — Sound and camera controls

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `web/hub/av.js` | create | `mountAv(root, api, device)` |
| `web/hub/hub.js`, `web/hub/hub.css` | edit | tab, `.av*` |
| `web/i18n/*.json` | edit | `hub.av.*` |
| `android/app/src/main/java/com/ghostdesk/android/ui/av/AvScreen.kt` | create | the same for Android |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt` | edit | menu "Sound & camera" |
| `android/app/src/main/java/com/ghostdesk/android/AppRoutes.kt` | edit | route `AV` |
| `tests/hub-av.test.mjs` | create | which choices are shown |

**Edit instructions**

1. Three cards: "Use as speaker", "Use as microphone", "Use as webcam", each with one sentence, a switch, and while on: level bars or a small picture (at most 5 frames per second), mute, front or back camera.
2. A choice that cannot work is not shown; the reasons are in one line below: "A phone can lend its microphone, but cannot use one." After switching on the webcam: "Choose 'GhostDesk: <name>' as camera in your app."
3. Waiting for consent: ghost `listening`, "Allow it on <name>."

**Do not touch**

- `av/**`, `gd_av.c`

**Verification**

```bash
node --experimental-default-type=module --test tests/hub-av.test.mjs tests/i18n.test.mjs
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.AvTest' :app:assembleDebug)
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `av.js` ~200, `AvScreen.kt` ~260.

**Context Sync and rollback**

- Sync: none.
- Rollback: `git checkout -- web/hub/hub.js web/hub/hub.css web/i18n/*.json android/app/src/main/java/com/ghostdesk/android/ui/hub/DeviceCard.kt android/app/src/main/java/com/ghostdesk/android/AppRoutes.kt`, then delete the created files.

## Slice 37 — Cast source on Linux

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_cast_cache.h`, `linux/src/services/gd_cast_cache.c` | create | each part once |
| `linux/src/services/gd_cast_source.h`, `linux/src/services/gd_cast_source.c` | create | file, address, yt-dlp |
| `linux/src/services/gd_cast_hls.h`, `linux/src/services/gd_cast_hls.c` | create | playlists rewritten |
| `linux/src/services/gd_cast_http.h`, `linux/src/services/gd_cast_http.c` | create | the temporary server |
| `linux/src/util/tr_curl.h` | edit | constants for range, header function, redirect limit, protocols |
| `linux/tests/test_cast_relay.c` | create | against a small test server |
| `linux/CMakeLists.txt` | edit | sources and test |

Read only: `icm/docs/nearby-services.md`; `linux/src/tailhttp/tailhttp.h`, `linux/include/tr_proc.h`; `linux/src/services/gd_services.h`, `linux/src/nearby/tr_nearby_channel.h`.

**Edit instructions**

1. `gd_cast_cache`: blocks of 1 MiB in an unlinked temporary file, at most 512 MiB, least recently used out first. `gd_cast_cache_read(cache, source, offset, buf, len, stop)`; several readers that want one block wait for a single download. Three failures in a row end the source with `connection`.
2. Sources: a local file (opened once, `O_NOFOLLOW`, ordinary files only); an `http` or `https` address through libcurl with byte ranges; if the server knows no ranges, one download from the start and seeking only where it has arrived. At most 5 redirects, only to http and https, no credentials in addresses. The address actually connected to is checked (`CURLOPT_OPENSOCKETFUNCTION`): loopback and link-local are always refused; a private address is allowed only when the owner's own link names a private host, never through a redirect or a playlist of a public one. So a website cannot reach the owner's router or this host.
3. Page links: when the type is `text/html` and `yt-dlp` is in the path, run `yt-dlp --no-playlist --no-warnings -f "b[ext=mp4]/b" -g -- <address>` with `tr_proc_capture`, no shell, 30 s, and use the one address it prints. Not installed: "This is a web page, not a video. Install yt-dlp to cast from it." Never installed or updated by us.
4. HLS: a playlist is recognised by `#EXTM3U`. Every address in it, also in `URI="…"`, is replaced by `/c/<token>/r/<n>`, where `<n>` is a number in a table of the source; at most 4 096 entries, the oldest leave with live streams. A receiver can name only numbers, never an address. Encrypted parts pass through with their keys; `SAMPLE-AES` and Widevine give `drm`.
5. Server: own `tailhttp` on a free port while something is cast. Paths of C9. Each receiver has a token of 64 hex digits bound to its address, compared in constant time; 5 receivers, 4 connections each. `Range` is answered with 206, a wrong one with 416. Types from a fixed table; `X-Content-Type-Options: nosniff`, `Referrer-Policy: no-referrer`, `Cache-Control: no-store`.
6. Tests: five readers fetch each block once (counted at the test server); ranges; no range support; a broken upstream; a playlist with relative and absolute addresses; an unknown number 404; a wrong token and a right token from another address 403; a redirect to `127.0.0.1` refused; the sixth receiver.

**Do not touch**

- changing format or size of videos (no ffmpeg)

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_cast_relay)$'
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `gd_cast_cache.c` ~300, `gd_cast_source.c` ~330, `gd_cast_hls.c` ~230, `gd_cast_http.c` ~330.

**Context Sync and rollback**

- Sync: `icm/_rules/11-stack-adapters.md`: the temporary port, open in a firewall only for the local network.
- Rollback: `git checkout -- linux/src/util/tr_curl.h linux/CMakeLists.txt`, then delete the created files.

## Slice 38 — Cast control and browser player

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_cast.h`, `linux/src/services/gd_cast.c` | create | service `cast`, both directions |
| `linux/src/services/gd_services.c` | edit | register |
| `linux/src/cli_cast.c` | create | `ghostdesk cast` |
| `linux/src/main.c`, `linux/src/cli_commands.h` | edit | the command |
| `web/cast/index.html`, `web/cast/cast.css`, `web/cast/cast.js` | create | the player page |
| `web/cast/hls.light.min.js`, `web/cast/THIRD_PARTY.md` | create | hls.js, Apache-2.0 |
| `scripts/minify-web.py` | edit | leave `*.min.js` as it is |
| `linux/tests/test_cast.c` | create | control |
| `linux/CMakeLists.txt` | edit | sources and test |

Read only: `icm/docs/nearby-services.md`; `linux/src/services/gd_services.h`, `linux/src/nearby/tr_nearby_channel.h`.

**Edit instructions**

1. Protocol C9. As source: `start {device ids, what}`, `cmd {do, pos}`, `add {device}`, `drop {device}`, `stop`. All receivers follow one clock: the source keeps `playing`, `pos` and the time of both, and sends it on each change and every 5 s; a receiver more than 1.5 s off jumps, one between 0.3 and 1.5 s off plays at 0.95 or 1.05 speed until it is right.
2. As receiver: after `judge` (C2) the host builds `http://<address of the source>:<port>/c/<token>/` from the connection itself, checks it, and opens it with the default browser (`xdg-open`; the headless build prints it). The page reports its state to the source by `POST /c/<token>/state`; when the page is closed for 10 s, the receiver has left.
3. Player page: black, video, picture or sound with title; controls hide after 3 s; play, seek, volume, full screen; Space, arrows, F, M. If the browser forbids starting with sound: "Tap to play" with ghost `casting`. Lost: `offline`, tries for 30 s. `hls.light.min.js` is loaded only when `canPlayType('application/vnd.apple.mpegurl')` is empty.
4. Take `hls.light.min.js` 1.6.x from the npm package `hls.js` (`https://registry.npmjs.org/hls.js/`), compare its integrity value with the registry's, and note version, source, licence and SHA-256 in `THIRD_PARTY.md`.
5. Command: `ghostdesk cast <device name or code> <file or address>`, `ghostdesk cast stop`. Ends with a clear sentence when several devices have that name.
6. Tests: clock and correction as pure functions, an address that is not the peer's is refused, leaving after 10 s, `drm` and `unavailable` reach the sender as sentences.

**Do not touch**

- casting the screen — the viewer does that

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -R '^(test_cast|test_cast_relay)$'
sha256sum web/cast/hls.light.min.js | cut -c1-64 | grep -qFf - web/cast/THIRD_PARTY.md
```

Pass when: every command exits 0 and `ctest` reports 0 failed tests and at least one run.

**Line cap and boundaries**

- `gd_cast.c` ~380, `cli_cast.c` ~130, `cast.js` ~280, `cast.css` ~150. `hls.light.min.js` is one minified file under 500 lines.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md`, `web/CONTEXT.md`.
- Rollback: `git checkout -- linux/src/services/gd_services.c linux/src/main.c linux/src/cli_commands.h scripts/minify-web.py linux/CMakeLists.txt`, then delete the created files.

## Slice 39 — Background tab keeps its cast

Closes slice 38, whose files are still uncommitted: they are committed together with this slice.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `web/cast/cast.js` | edit | `poll`, new listeners at the end of `start` |
| `linux/src/services/gd_cast_internal.h` | edit | `PAGE_HIDDEN_MS`, `recv_t.hidden` |
| `linux/src/services/gd_cast_link.c` | edit | `seen`, `heard` |
| `linux/tests/test_cast.c` | edit | `test_hidden_page` |
| `tests/cast-player.test.mjs` | edit | the state body |
| `icm/docs/nearby-services.md` | edit | C9 |

**Edit instructions**

1. `gd_cast_internal.h`: `#define PAGE_HIDDEN_MS 90000 /* browsers run a hidden tab's clock once a minute */`; `bool hidden;` in `recv_t`.
2. `gd_cast_link.c`, `seen(r)`: `until = gd_cast_now() + (r->hidden ? PAGE_HIDDEN_MS : PAGE_GONE_MS)`. In `heard`, for `t = "state"`: `r->hidden = tr_jv_bool(tr_jv_get(root, "hidden"), false)` before anything returns, then set `until` again by the same rule.
3. `heard`, new `t = "bye"`: `gd_cast_leave(c, r, "left", 0)` and return true. It is checked before the phase check's other messages, but still only while `CASTING`.
4. `cast.js`: export `stateBody(at, pos, dur, hidden)` returning `{ t: 'state', at, pos, dur, hidden }` and use it in `poll`. On `visibilitychange` post it at once. On `pagehide` with `event.persisted === false`: `navigator.sendBeacon('state', JSON.stringify({ t: 'bye' }))`.
5. Tests: C — a receiver that said `hidden:true` is still there after 11 s of the test clock and gone after 91 s; `bye` ends it at once with `left`. JS — `stateBody` holds the four values.

**Do not touch**

- `web/cast/hls.light.min.js`, `gd_cast_http.c`; no cast page in the hub, no Android part (both are 2.2.0)

**Verification**

```bash
node --experimental-default-type=module --test tests/cast-player.test.mjs
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -j4 -R '^(test_cast|test_cast_relay)$'
```

Pass when: every command exits 0 and `ctest` reports 2 tests, 0 failed.

**Line cap and boundaries**

- `cast.js` ~262, `gd_cast_link.c` ~310.

**Context Sync and rollback**

- Sync: C9 in `icm/docs/nearby-services.md`.
- Rollback: revert this commit; slice 38 goes with it.

## Slice 40 — Viewer: LAN buffer and honest warning

Why: below 3 ms of ping, thus only on a good LAN, the viewer asks for no buffer at all; on 4G it asks for 30 to 50 ms. Every late packet then costs a frame, and five lost frames in a second for four seconds show "Slow connection", although the network is fine. Stands on reading the code; slice 41 and the test with the Pixel 5 prove it.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `web/stream-health.js` | create | `nextBuffer`, `createWeakNetworkDetector` (moved) |
| `web/codec.js` | edit | `createJitterBufferController` |
| `web/overlay.js` | edit | import and re-export of the detector, `sampleHud` |
| `web/panel-stream.js` | edit | `formatNetworkPath` |
| `web/i18n.js`, `web/i18n/*.json` | edit | `net.deviceBehind`, `net.lowerQuality`, `read.lan` |
| `tests/stream-health.test.mjs` | create | both functions |
| `web/CONTEXT.md` | edit | the new file |

**Edit instructions**

1. `nextBuffer({ rttMs, droppedDelta, extra = 0 })` returns `{ targetMs, extra }`. Base: `rttMs >= 80` → 50, `>= 20` → 30, else 20. `droppedDelta >= 3` → `extra = min(extra + 15, 45)`; `droppedDelta === 0` → `extra = max(extra - 5, 0)`; else unchanged. `targetMs = base + extra`. `rttMs` null → `{ targetMs: null, extra }`, and the caller changes nothing.
2. `createJitterBufferController.probe`: read `framesDropped` of the `inbound-rtp` report with `kind === 'video'`, take the difference to the last probe (0 at the first one), call `nextBuffer`, keep `extra`, `apply(targetMs)`. Remove the four `apply` lines with 50, 30, 0 and `null`. After the start-up steps probe every 2000 ms instead of 5000.
3. Move `createWeakNetworkDetector` to `stream-health.js` and re-export it from `overlay.js`. `sample` also returns `cause`: `'network'` for loss ≥ 5 % or ping ≥ 220 ms, `'device'` when only dropped frames speak. A change of cause starts the streak anew.
4. `sampleHud`, at a trigger: `device` → `t('net.deviceBehind')` with the button `t('net.lowerQuality')` that calls `setQuality('saver')`; with `saver` already on, no button. `network` → as now, but `net.slowHintCheckRelay` only when `hudPath.startsWith('relay:')`, else `net.slowHint`.
5. `formatNetworkPath('lan')` returns `t('read.lan')`. In `parts` of `sampleHud` show `formatNetworkPath(hudPath)` always, not only for a relay.
6. Strings with `.blocks/i18n-add.py`, all nine languages: "This device cannot keep up with the picture", "Lower quality", "Local network".

**Do not touch**

- `web/session.js`, `web/quality.js`; no change to bitrates or resolutions

**Verification**

```bash
node --experimental-default-type=module --test tests/stream-health.test.mjs tests/hud.test.mjs tests/i18n.test.mjs tests/codec-sdp.test.mjs
python3 scripts/minify-web.py --check
```

Pass when: both exit 0. The tests assert: ping 1, 8 and 16 ms → 20; 45 → 30; 90 → 50; three probes with 5 drops → 65, never above 95; loss 6 % for 9 samples → `network`; 6 dropped frames without loss → `device`.

**Line cap and boundaries**

- `stream-health.js` ~90; `codec.js` ≤ 485; `overlay.js` shrinks. `stream-health.js` imports nothing.

**Context Sync and rollback**

- Sync: `web/CONTEXT.md`.
- Rollback: revert this commit.

## Slice 41 — TailRTC: paced keyframes on a LAN

Why: with less than 15 ms of ping the sender may send 256 KiB at once and never pauses inside a frame, so a whole keyframe hits the Wi-Fi in one burst. On 4G it is paced. Baseline on 2026-12-26: 9 of 9 TailRTC tests pass with OpenSSL.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `tailrtc/src/tailrtc_media.c` | edit | `compute_pacer_params`, `tailrtc_drain_tx_slab`, `tailrtc_update_playout_delay` |
| `tailrtc/src/rtp_rtcp.c` | edit | `tailrtc_rtp_sender_update_playout_delay` |
| `tailrtc/src/tailrtc_internal.h` | edit | three constants |
| `tailrtc/tests/test_rtp_packetizer.c` | edit | `test_lan_keyframe_is_paced`, `test_playout_delay_rtt_wire_extension` |
| `tailrtc/CONTEXT.md` | edit | pacing |

**Edit instructions**

1. `tailrtc_internal.h`: `TAILRTC_LAN_PACE_BPS 120000000.0`, `TAILRTC_LAN_BURST_BYTES 65536.0`, `TAILRTC_LAN_RESUME_BYTES 16384.0`.
2. `compute_pacer_params`, clean LAN: `pacing_bps = max(target_bps * 2.5, TAILRTC_LAN_PACE_BPS)` and `max_burst_bytes = TAILRTC_LAN_BURST_BYTES`. The other two branches stay as they are.
3. `tailrtc_drain_tx_slab`: remove the condition `if (!(clean_lan && rtc->tx_mid_frame))`, so that a frame can pause in the middle. Wait time there: `(deficit_bytes + (clean_lan ? TAILRTC_LAN_RESUME_BYTES : 0)) / bytes_per_us + 1`, with the limits 50 and 15000 µs as now. One wake-up then sends about 14 packets.
4. Playout delay in the packets, in both functions: ping below 20 ms → maximum 40 ms (`4u`), else 100 ms (`10u`). No value may leave the old one standing. An impaired path keeps 100 to 350 ms.
5. Test: `test_lan_keyframe_is_paced` with two UDP sockets on 127.0.0.1, a real SRTP context as in `test_dtls_srtp.c`, `bwe.min_rtt_ms = 2`, `bwe.target_bps = 20000000` and one frame of 300 packets: the first call returns 3 and sent between 60000 and 68000 bytes; calls after the time it asks for send all 300 in order within 60 ms. The table in the playout test becomes `{1.5, 8.0, 17.0, 45.0}` → `{4, 4, 4, 10}`.

**Do not touch**

- `bwe.c`, the retransmission limits, `windows/**`; no FEC

**Verification**

```bash
cmake -S tailrtc -B tailrtc/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DTAILRTC_CRYPTO_BACKEND=openssl && cmake --build tailrtc/build && ctest --test-dir tailrtc/build --output-on-failure -j9
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
```

Pass when: every command exits 0 and `ctest` reports 9 tests, 0 failed.

**Line cap and boundaries**

- `tailrtc_media.c` ~752 (has a cap exception). If `tailrtc/build` is not ignored by git, add it to `.gitignore`.

**Context Sync and rollback**

- Sync: `tailrtc/CONTEXT.md`.
- Rollback: revert this commit; slice 40 works without it.

## Slice 42 — Host: local path first, and its own id

Why: a viewer that opened the computer by its Tailscale address gets only the Tailscale address for the picture, also on the same Wi-Fi. A viewer on the LAN gets the Tailscale address first.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/host/tr_host_route.h`, `linux/src/host/tr_host_route.c` | create | `gd_route_t`, `gd_route_pick`, `gd_route_local`, `gd_route_lan_of` |
| `linux/src/host/tr_host_offer.c` | edit | "Collect host IPs for ICE answer" |
| `linux/src/host/tr_host_internal.h` | edit | `tr_session_t.lan` |
| `linux/src/host/tr_host_media.c` | edit | `tr_host_create_rtc` |
| `linux/src/host/tr_host_status.c`, `linux/src/host/tr_host_sessions.c` | edit | `networkPath`, `nearbyId` |
| `linux/tests/test_host_route.c` | create | the table below |
| `linux/tests/test_host_media_wire.c`, `linux/CMakeLists.txt` | edit | source and test |

**Edit instructions**

1. `gd_route_t { char ip[16]; uint32_t mask; int prio; }`, `prio` from `tr_tailscale_iface_priority`. `gd_route_local(gd_route_t *out, size_t max)` reads `getifaddrs`: IPv4, up, no loopback.
2. `bool gd_route_lan_of(const char *peer, const gd_route_t *l, size_t n, char ip[16])`: the own address with `prio == 2` in whose subnet `peer` lies. `peer` may be `a.b.c.d:port`; anything else is false.
3. `size_t gd_route_pick(const char *caller, const char *tailnet_ip, const char *peer_lan, const gd_route_t *l, size_t n, char out[8][64], bool *lan)`. Caller on a LAN of ours: that own address, other `prio 2`, then 0, then 1. Caller through Tailscale: with `peer_lan` on a LAN of ours, that own address and then `tailnet_ip`; else only `tailnet_ip`. `*lan` is true in the two LAN cases. Virtual bridges (3) only when nothing else exists; nothing at all gives `127.0.0.1`.
4. `tr_host_handle_offer`: replace the block by these calls. `peer_lan` is `cur_addr` of the entry in `host->ts.peers` whose `ipv4` or `ipv6` is the caller. Is it empty or not on our LAN, ask `tr_tailscale_query` once into a local copy, without `host->mu`; a failure means no LAN path. Set `s->lan`; `tr_host_create_rtc` sets `tailscale_only` only when `!s->lan` as well. The DTLS fingerprint from the signed-in offer still decides who may connect.
5. `networkPath` in the status and in `/stats`: `"lan"` when `s->lan`, else as now.
6. `build_status_json`: `tr_jb_kv_str(&jb, "nearbyId", …)` from the new `void tr_host_nearby_own_id(struct tr_host_nearby *, char out[33])`, which takes the lock of that struct; empty without nearby sharing. The reduced answer for callers that are not signed in stays without it; `test_peers_auth` asserts that.

**Do not touch**

- `tr_tailscale_local_ipv4s` and the share link order, `tailrtc/**`

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -j4 -R '^(test_host_route|test_host_media_wire|test_tailscale|test_peers_auth|test_host_nearby)$'
```

Pass when: every command exits 0 and `ctest` reports 5 tests, 0 failed. `test_host_route` holds: LAN caller 192.168.0.165 → `192.168.0.174` first; caller 100.96.202.23 with `192.168.0.165:38881` → LAN, then Tailscale, `lan` true; the same with `203.0.113.5:41641` or empty → only Tailscale, `lan` false; an address inside `docker0` is no LAN.

**Line cap and boundaries**

- `tr_host_route.c` ~150; `tr_host_offer.c` shrinks.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md`, status fields in `icm/_rules/11-stack-adapters.md`.
- Rollback: revert this commit.

## Slice 43 — One service name

Why: KDE keeps the permission per application. The portal here (1.18.4) reads the application from the unit name with `^app-(?:[[:alnum:]]+\-)?(.+?)(?:@[[:alnum:]]*|\-autostart)?\.service$`, seen in its binary. `ghostdesk-host.service` does not match and counts as nobody; `app-ghostdesk.service` is `ghostdesk`.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/packaging/ghostdesk-host.service` → `linux/packaging/app-ghostdesk.service` | rename | content unchanged |
| `linux/packaging/deb/build-deb.sh` | edit | `SVC_NAME`, a link for the old name |
| `linux/src/util/gd_service.h`, `linux/src/util/gd_service.c` | create | below |
| `linux/src/host/tr_update.c` | edit | `tr_update_format_command_for_platform` |
| `linux/tests/test_update_check.c` | edit | the unit name |
| `linux/tests/test_service.c`, `linux/CMakeLists.txt` | create / edit | the new file |
| `install.sh`, `README.md`, `linux/README.md` | edit | the unit name |

**Edit instructions**

1. `build-deb.sh`, full package: `SVC_NAME="app-ghostdesk.service"` and `ln -s app-ghostdesk.service "${STAGE_DIR}/usr/lib/systemd/user/ghostdesk-host.service"`, so that an enabled old name still starts the new unit. The headless package stays as it is.
2. `gd_service.h`: `GD_SERVICE_UNIT "app-ghostdesk.service"`, `GD_SERVICE_OLD "ghostdesk-host.service"`, `void gd_service_unit_of(const char *cgroup, char *out, size_t cap)` (last path part of the line `0::`, empty when it is no `.service`), `bool gd_service_inside(void)`, `bool gd_service_usable(void)` (`systemctl` exists, `systemctl --user show-environment` works, `/usr/bin/ghostdesk` can be run), `bool gd_service_active(void)`, `bool gd_service_ensure(char *err, size_t cap)`, `bool gd_service_start(bool again, char *err, size_t cap)`, `bool gd_service_stop(void)`.
3. `gd_service_ensure`: an update over the air brings no unit file. Without `/usr/lib/systemd/user/app-ghostdesk.service` write the same text to `$XDG_CONFIG_HOME/systemd/user/app-ghostdesk.service` (else `~/.config`), when it is missing or differs. With the packaged one, remove our copy, and only if its text is ours. Then: a link `ghostdesk-host.service` in `graphical-session.target.wants` or `default.target.wants` of the user is removed and the new unit enabled. `daemon-reload` after any change. No other file is touched.
4. `gd_service_start`: `gd_service_ensure`, then `systemctl --user reset-failed` and `start` or `restart` of the unit, 5 s each. False with the last line of the output in `err`.
5. `tr_update.c`: in both command texts `is-enabled`, `reenable` and `restart` use the new name; before them `systemctl --user disable --now ghostdesk-host.service 2>/dev/null;`.
6. `test_service.c` in a temporary `XDG_CONFIG_HOME`: five cgroup texts (new unit, old unit, `app-org.kde.konsole-123.scope`, session scope, empty); the unit file is written once and not again; a file with foreign text stays.

**Do not touch**

- `main.c`, `cli_commands.c`, `tr_ota.c`, the panel — slice 44

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -j4 -R '^(test_service|test_update_check)$'
bash -n install.sh linux/packaging/deb/build-deb.sh
```

Pass when: every command exits 0 and `ctest` reports 2 tests, 0 failed.

**Line cap and boundaries**

- `gd_service.c` ~230. It may use `tr_proc` and `tr_settings`, nothing from `host/` or `panel/`.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md`, unit name in `icm/_rules/11-stack-adapters.md` and `icm/docs/roadmap-todos.md`.
- Rollback: revert this commit; the old link keeps working.

## Slice 44 — Every start goes through the service

Why: right now this computer runs `~/.local/share/ghostdesk/ota/v1.10.0/ghostdesk up`, started by the switch in the panel, while the service is stopped. KDE sees another application and asks again. The log also holds 45 failed starts because the port was taken by such a second host.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/main.c` | edit | `cmd_up`, the log hint in `print_local_diagnostics` |
| `linux/src/cli_commands.c` | edit | `gd_cmd_stop`, `gd_cmd_update` |
| `linux/src/host/tr_ota.c`, `linux/src/host/tr_ota.h` | edit | `gd_ota_request_restart` |
| `linux/src/panel/tr_panel_state.c` | edit | `k_systemd_service_name` |
| `linux/src/util/gd_service.c`, `linux/src/util/gd_service.h` | edit | `gd_service_wants`, `gd_service_hand_over` |
| `linux/tests/test_service.c`, `linux/tests/test_ota.c` | edit | the decision |
| `linux/CMakeLists.txt` | edit | `gd_service.c` for the tests that link `tr_ota.c` |

**Edit instructions**

1. `bool gd_service_wants(int argc, char **argv, const char *self, bool usable)`, pure: true when `usable`, `self` is `/usr/bin/ghostdesk` or lies in `/.local/share/ghostdesk/ota/`, and the arguments hold nothing but `--no-qr`. A build from the source tree, `--port`, `--headless` and `--foreground` keep the way they have.
2. `cmd_up` without `--foreground`, when it wants the service: already answering and `gd_service_active()` → "already running", as now. Answering without it → `gd_cmd_stop`, then start. Then `gd_service_start(false)`, wait up to 5 s for the status, print the same lines; the log line is `journalctl --user -u app-ghostdesk.service`. On failure print the reason and go on with the old way.
3. `cmd_up --foreground` inside the old unit (cgroup says `ghostdesk-host.service`): `gd_service_hand_over()` runs `systemd-run --user --collect --quiet sh -c 'systemctl --user stop ghostdesk-host.service; systemctl --user start app-ghostdesk.service'` after `gd_service_ensure`, waits for SIGTERM at most 15 s and exits with 0. This moves an installation that updated itself from 1.10. If `systemd-run` fails, it goes on in place.
4. `gd_cmd_stop`: stops the new unit, the old one and the headless one, then strays as now. `gd_cmd_update`: after the stop, `gd_service_start(false)` when usable, else as now.
5. `gd_ota_request_restart`: usable → `systemctl --user restart --no-block app-ghostdesk.service` after `gd_service_ensure`; else the shell line as now. The panel's switch calls `<self> up` and `<self> stop` and needs no change; its autostart uses `GD_SERVICE_UNIT`.
6. Tests: the table of `gd_service_wants` with eight rows. No test calls the real `systemctl`: `test_service` puts a script of that name first in `PATH`.

**Do not touch**

- the headless service, the tray, `gd_session_env_*`

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -j4 -R '^(test_service|test_ota|test_session_env|test_panel_nearby)$'
! grep -rn "ghostdesk-host" linux/src --include=*.c --include=*.h | grep -v gd_service
```

Pass when: every command exits 0 and `ctest` reports 4 tests, 0 failed.

**Line cap and boundaries**

- `gd_service.c` ~300, `main.c` ~965 and `tr_panel_state.c` (have exceptions), `cli_commands.c` ≤ 480.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md`.
- Rollback: revert this commit.

## Slice 45 — KDE asks once

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/capture/tr_portal_internal.h` | edit | `tr_portal_after_failure` |
| `linux/src/capture/tr_portal_session.c` | edit | loop in `portal_session_open_impl` |
| `linux/src/host/tr_host_portal.c` | create | `tr_host_handle_portal` |
| `linux/src/host/tr_host_http.c`, `linux/src/host/tr_host_internal.h` | edit | route |
| `linux/src/cli_authorize.c` | create | `gd_cmd_authorize` (moved), `ask_preapproval` |
| `linux/src/cli_commands.c`, `linux/src/cli_commands.h` | edit | `gd_local_http_req_wait` |
| `linux/tests/test_portal_pipewire.c`, `linux/tests/test_host_hub.c` | edit | below |
| `install.sh`, `linux/CMakeLists.txt` | edit | `--preapprove-portal`; sources |

**Edit instructions**

1. `static inline tr_portal_next_t tr_portal_after_failure(bool had_token, bool started, bool done, uint32_t response)` with `{ bool retry, clear; }`. No token → neither. `Start` answered 2 → both. `Start` answered 1, the person said no → neither. `Start` without an answer → neither. A failure before `Start` → retry without the token, and keep the file. The loop uses only this; a token is replaced only by a new one.
2. `POST /api/portal/authorize`, only for this computer (`local && !is_direct_req`, else 403 "Local access required."): body `{"virtual":bool}`. Calls `tr_portal_phys_acquire(true)`, with `virtual` also `tr_portal_session_open_virtual(true)` when no virtual stream came along. Answer `{"ok":true,"saved":bool,"virtual":bool}` or 409 "The permission was not given.". One at a time; a second one gets 409 "A permission window is already open.". The session stays open for the next viewer.
3. `gd_local_http_req_wait(port, method, path, body, seconds)`; `gd_local_http_req` calls it with 2.
4. `gd_cmd_authorize`: service usable → start it if it is not active, then this request with 75 s. Otherwise the portal in this process, as now. Options `--physical-only`, `--force` as now, new `--preapprove`.
5. `ask_preapproval`, only with `KDE` in `XDG_CURRENT_DESKTOP` and `flatpak` in the path, and when `flatpak permissions kde-authorized` has no line with `remote-desktop` and `ghostdesk`. At a terminal: "Let GhostDesk see and control this desktop without KDE asking again? Any program that runs as GhostDesk gets this right. [Y/n]". Yes, or `--preapprove` → `flatpak permission-set kde-authorized remote-desktop ghostdesk yes`, then print how to undo it: `flatpak permission-remove kde-authorized remote-desktop ghostdesk`. No terminal and no option → nothing.
6. `install.sh`: `--preapprove-portal` hands `--preapprove` to `ghostdesk authorize`; the question itself exists only in the program. Tests: six rows of `tr_portal_after_failure`; the route refuses a caller without the local key.

**Do not touch**

- `tr_portal_eis.c`, `tr_portal_monitor.c`; old entries in the permission store stay

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -j4 -R '^(test_portal_pipewire|test_host_hub|test_local_auth|test_service)$'
bash -n install.sh
```

Pass when: every command exits 0 and `ctest` reports 4 tests, 0 failed. No test opens a real permission window.

**Line cap and boundaries**

- `cli_authorize.c` ~150, `tr_host_portal.c` ~90, `cli_commands.c` shrinks.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md`, route in `icm/_rules/11-stack-adapters.md`.
- Rollback: revert this commit; `flatpak permission-remove kde-authorized remote-desktop ghostdesk`.

## Slice 46 — Android: one card for one computer

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/data/Models.kt` | edit | `MachineAddress`, `SavedMachine.addresses`, `MachineStatus.Online.deviceId` |
| `android/app/src/main/java/com/ghostdesk/android/data/MachineMerge.kt` | create | `mergeMachines` |
| `android/app/src/main/java/com/ghostdesk/android/data/MachineRepository.kt` | edit | `upsert`, `link`, `load` |
| `android/app/src/main/java/com/ghostdesk/android/data/HostApiClient.kt` | edit | `probeStatus` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubViewModel.kt` | edit | `refreshAllStatuses`, `saveFromInput` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubDevices.kt` | edit | `nearbyWithoutSaved` |
| `android/app/src/test/java/com/ghostdesk/android/MachineMergeTest.kt` | create | below |

**Edit instructions**

1. `@Serializable data class MachineAddress(val url: String, val token: String = "")`; `SavedMachine.addresses: List<MachineAddress> = emptyList()` holds every known address except `baseUrl`. Older versions ignore the field and still open `baseUrl`.
2. `mergeMachines(list)`: entries with the same non-empty `deviceId` become one. The one connected last gives `id`, `name`, `baseUrl` and `token`. `addresses` is all other addresses, one per URL without regard to case; of two equal ones the one with a token stays, of two tokens that of the entry connected last. `lastConnectedMs` is the largest, `addedAtMs` the smallest, `tailnetUrl` the first that is not empty. Entries without `deviceId` stay as they are. Order as in `load`.
3. `load`, `link` and `upsert` pass their result through `mergeMachines` before saving. `upsert` without `existingId` also finds an entry by one of its `addresses`, and then changes only that address's token.
4. `probeStatus` reads `nearbyId` when it is 32 characters of `0-9a-f`, else "". `refreshAllStatuses` and `saveFromInput` call `link` with it. Has the entry another `deviceId` already, nothing is linked: that address now belongs to another computer, and the card shows it as offline.
5. `nearbyWithoutSaved` compares with `baseUrl` and all `addresses`.
6. Tests: LAN and Tailscale entry of one computer → one, both tokens there; three entries; equal URL with and without token; two computers without id stay two; JSON of 1.10 loads; saving twice changes nothing.

**Do not touch**

- `hubGroups`, `NearbyHub`; the file stays `machines.json`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.MachineMergeTest' --tests 'com.ghostdesk.android.HubDevicesTest' --tests 'com.ghostdesk.android.HubConnectTest' :app:assembleDebug)
```

Pass when: exit 0.

**Line cap and boundaries**

- `MachineMerge.kt` ~60, no Android import. `HubViewModel.kt` ≤ 320.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md`.
- Rollback: revert this commit. Merged cards stay merged; no token is lost.

## Slice 47 — Android: fastest address opens

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/data/MachineRoute.kt` | create | `isLanAddress`, `pickAddress` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubViewModel.kt` | edit | `open`, `opening` |
| `android/app/src/main/java/com/ghostdesk/android/ui/hub/HubConnect.kt` | edit | `end` |
| `android/app/src/main/java/com/ghostdesk/android/AppNav.kt` | edit | `onOpen`, after "Add computer" |
| `android/app/src/main/java/com/ghostdesk/android/MainActivity.kt` | edit | automatic reconnect, `onLaunchViewer` |
| `android/app/src/test/java/com/ghostdesk/android/MachineRouteTest.kt` | create | below |
| `android/app/src/test/java/com/ghostdesk/android/HubConnectTest.kt` | edit | fallback |

**Edit instructions**

1. `isLanAddress(url)`: the host is a literal IPv4 address in 10/8, 172.16/12, 192.168/16 or 169.254/16. 100.64/10 and names are not. No name is looked up.
2. `suspend fun pickAddress(machine, probe: suspend (MachineAddress) -> MachineStatus, lanFirstMs: Long = 1200): MachineAddress?` asks all addresses at once, each with its own token only. An answer counts when it is `Online` and its `deviceId` is empty or the machine's. A LAN answer wins at once. After `lanFirstMs`, or once every LAN address has failed, the first other answer wins. Nobody → null. One address only → returned without asking.
3. `HubViewModel.open(machine, onReady: (SavedMachine) -> Unit)`: calls `pickAddress`, then `onReady(machine.copy(baseUrl, token))`; null → `machine` as it is, so that the viewer shows its own error. `opening: StateFlow<String?>` is the machine's id meanwhile: the card shows its busy look, and a second tap does nothing. Nothing is saved.
4. All three places that open a saved computer go through `open`: a tap, "Add computer", the automatic reconnect.
5. `HubConnect.end`: a request that ended with `unreachable`, `connection`, `timeout` or `unavailable` for an item with a saved `machine` and the purpose `View` calls the new parameter `fallback(machine)` instead of the message; the view model passes `open`.
6. Tests with virtual time: LAN in 300 ms and Tailscale in 50 ms → LAN; LAN dead and Tailscale in 50 ms → Tailscale as soon as LAN failed, at most 1200 ms; another `deviceId` at the LAN address → Tailscale; `declined` has no fallback.

**Do not touch**

- `NearbyTransfer.kt` (`reach` already prefers the LAN), `ViewerActivity.kt`

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.MachineRouteTest' --tests 'com.ghostdesk.android.HubConnectTest' :app:assembleDebug)
```

Pass when: exit 0.

**Line cap and boundaries**

- `MachineRoute.kt` ~80, `HubViewModel.kt` ≤ 345, `AppNav.kt` ≤ 330.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md`.
- Rollback: revert this commit.

## Slice 48 — Android: tokens, camera, service types

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/AndroidManifest.xml` | edit | `allowBackup`, `dataExtractionRules` |
| `android/app/src/main/res/xml/data_extraction_rules.xml` | create | excludes everything |
| `android/app/src/main/java/com/ghostdesk/android/av/AvForegroundService.kt` | edit | `onStartCommand`, `show`, the collector |
| `android/app/src/main/java/com/ghostdesk/android/av/AvPicture.kt` | create | `avNv21` (moved), `avUpright` |
| `android/app/src/main/java/com/ghostdesk/android/av/AvCamera.kt` | edit | `frame`, `bind`, `close` |
| `android/app/src/test/java/com/ghostdesk/android/AvTest.kt` | edit | below |

**Edit instructions**

1. Manifest: `android:allowBackup="false"`, `android:dataExtractionRules="@xml/data_extraction_rules"`. The file excludes the domains `root`, `file`, `database`, `sharedpref` and `external` in `cloud-backup` and in `device-transfer`. `machines.json` stays where it is. Clear text stays allowed: Android's rules know names, no address ranges, and computers are opened by address.
2. `internal fun avTypes(shown: List<AvShown>, sharing: Boolean): Int`: only what is in use now, plus `MEDIA_PROJECTION` when `sharing`. `onStartCommand` uses it instead of `fold(types)`.
3. The collector: when `avTypes(now, false)` lacks a type of `types`, call `show` with the smaller value. If Android refuses this, keep the running service and only change the notice: `show` gets a parameter `must`, and only `must = true` leads to `stopAll`.
4. `avUpright(nv21, width, height, degrees, out)`: 0 → the input; 180 → turned; 90 and 270 → the upright picture, scaled to the full height and centred between black bars (Y 16, UV 128), in the same width and height. The Linux webcam takes only 1280×720 and 640×480, so the size must not turn. For a target pixel in the content, `ux = cx * height / cw`, `uy = y * width / height`; 90: source `(uy, height - 1 - ux)`; 270: source `(width - 1 - uy, ux)`. `cw = height * height / width`, made even.
5. `AvCamera`: an `OrientationEventListener` sets `use.targetRotation` (0, 90, 180, 270 at 45° limits), started in `bind`, ended in `close`; `frame` turns by `imageInfo.rotationDegrees`. The NV21 arrays, the result and the `ByteArrayOutputStream` are fields and used again, on the worker thread only.
6. Tests: projection ended while a speaker plays → only `MEDIA_PLAYBACK`; a 4×2 picture turned by 0, 90, 180, 270, against values written out; the size of the result never changes.

**Do not touch**

- `ConsentActivity.kt`, `AvService.kt`, `gd_vcam.c`; `plain()` ends by itself, contrary to the first finding

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.AvTest' :app:assembleDebug)
```

Pass when: exit 0.

**Line cap and boundaries**

- `AvPicture.kt` ~90, `AvCamera.kt` ~190.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md`.
- Rollback: revert this commit.

## Slice 49 — Quiet chat connections close

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/nearby/tr_nearby_channel.h`, `linux/src/nearby/tr_nearby_channel.c` | edit | `tr_nearby_service_t.quiet_ms`, `pump`, `take_in`, `tr_nearby_channel_send` |
| `linux/src/services/gd_chat.c` | edit | `gd_chat_serve`, `on_close` |
| `linux/tests/test_nearby_channel.c`, `linux/tests/test_chat.c` | edit | below |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyChannel.kt`, `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyServices.kt` | edit | `quietMs` |
| `android/app/src/main/java/com/ghostdesk/android/chat/ChatService.kt` | edit | `quietMs`, `onClose` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyService.kt`, `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyNotifications.kt` | edit | `Role.LINK`, `service` |
| `android/app/src/sharedTest/java/com/ghostdesk/android/NearbyChannelTest.kt`, `android/app/src/test/java/com/ghostdesk/android/ChatTest.kt` | edit | below |
| `icm/docs/nearby-services.md` | edit | C1, chat |

**Edit instructions**

1. A service may name a quiet time in milliseconds, 0 for never. Each side notes when a packet other than a ping last went out or came in. After the quiet time it closes the channel with the reason `quiet`. Linux checks it in `pump` together with `check`; Android in `look`.
2. Chat uses 15000. No other service sets it: a walkie-talkie or a remote stays open while nobody touches it.
3. A message sent in the moment of closing must not wait: `on_close` with the reason `quiet` calls `gd_chat_deliver` for this thread, or `deliver(id)`, when something waits. Other reasons do not, or two devices could reconnect without end.
4. `NearbyService.role`: walkie-talkie, then ready, then a running transfer → `TRANSFER`, then an open channel → `LINK`, else `NONE`. `service(...)` takes the role; `LINK` says "Connected to a nearby device". "Transferring files" only appears for files.
5. Tests: with 200 ms, a channel with pings only closes with `quiet` on both systems, one with a packet every 100 ms stays for 1 s; a message right after the closing arrives over a new channel; the role table with six rows.

**Do not touch**

- the ping, the 30 s limit for a silent peer, other services

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -j4 -R '^(test_nearby_channel|test_chat)$'
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.NearbyChannelTest' --tests 'com.ghostdesk.android.ChatTest' :app:assembleDebug)
```

Pass when: every command exits 0 and `ctest` reports 2 tests, 0 failed.

**Line cap and boundaries**

- `tr_nearby_channel.c` is at 485: if it would pass 500, move `packet`, `append_locked`, `full_locked` and `drop_oldest_locked` to `tr_nearby_channel_queue.c` with an internal header.

**Context Sync and rollback**

- Sync: `icm/docs/nearby-services.md`.
- Rollback: revert this commit. An older peer takes `quiet` as any other ending.

## Slice 50 — Voice: exact clock, no old sound

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_tick.h` | create | `gd_tick_next` |
| `linux/src/services/gd_walkie.c` | edit | `tick_main` |
| `linux/src/nearby/tr_nearby_channel.h`, `linux/src/nearby/tr_nearby_channel.c` | edit | `TR_NEARBY_QUEUE_DROPPABLE`, `tr_nearby_channel_send` |
| `linux/tests/test_walkie_room.c`, `linux/tests/test_nearby_channel.c` | edit | below |
| `android/app/src/main/java/com/ghostdesk/android/walkie/WalkieService.kt`, `android/app/src/main/java/com/ghostdesk/android/walkie/WalkieWords.kt` | edit | `wake`, `tick`, `walkieNextTick` |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyChannel.kt` | edit | `send` |
| `android/app/src/test/java/com/ghostdesk/android/WalkieTest.kt`, `android/app/src/sharedTest/java/com/ghostdesk/android/NearbyChannelTest.kt` | edit | below |

**Edit instructions**

1. One rule on both sides, in microseconds: `next = previous + 20000`; if `now - next > 40000`, then `next = now`. So at most two steps are caught up, and a long stop is forgotten.
2. Linux: `tick_main` keeps `next` and sleeps with `clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, …)`, again after `EINTR`. After `pthread_cond_wait` it starts anew from now.
3. Android: `wake` schedules one `tick`; every `tick` plans the next one with `timer.schedule(…, NANOSECONDS)` from `walkieNextTick`, in a `finally`, unless the service went idle. `ticking` stays the handle.
4. Channel, both systems: at most 12 droppable packets wait (240 ms of sound). A new one pushes out the oldest droppable one, besides the limits of today. This also holds for sound, pictures and pointer movements, where old ones are worth nothing either.
5. Tests: 3000 steps that each take 3 ms of a test clock end within 40 ms of 60 s; after a stop of 1 s exactly one step follows at once. With a peer that does not read, 200 droppable packets leave 12, the newest ones, and a packet that must arrive is still there.

**Do not touch**

- the jitter buffers, the floor rules, the sound formats

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -j4 -R '^(test_walkie_room|test_walkie|test_nearby_channel|test_av|test_remote_wire)$'
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.WalkieTest' --tests 'com.ghostdesk.android.NearbyChannelTest' :app:assembleDebug)
```

Pass when: every command exits 0 and `ctest` reports 5 tests, 0 failed.

**Line cap and boundaries**

- `gd_tick.h` ~20, `gd_walkie.c` ~340, `WalkieService.kt` ≤ 450.

**Context Sync and rollback**

- Sync: queue limit in C1 of `icm/docs/nearby-services.md`.
- Rollback: revert this commit.

## Slice 51 — Voice: Opus on Linux

Sound goes from 256 to about 24 kbit/s. 2.0.0 is not released yet, so uncompressed sound is only needed for a device without an Opus encoder.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_voice.h`, `linux/src/services/gd_voice.c` | create | below |
| `linux/src/services/gd_walkie_internal.h` | edit | `VOICE`, `peer_t.opus`, codec state |
| `linux/src/services/gd_walkie.c` | edit | `judge`, `admit`, `accepted`, `from_member`, `from_owner`, `send_recorded` |
| `linux/src/services/gd_walkie_channel.c` | edit | `gd_walkie_take`, `gd_walkie_drop`, `gd_walkie_set_floor`, `gd_walkie_invite` |
| `linux/src/services/gd_walkie_page.c` | edit | arguments of `join` |
| `linux/tests/test_voice.c`, `linux/tests/test_walkie.c`, `linux/CMakeLists.txt` | create / edit | below |
| `linux/packaging/deb/build-deb.sh`, `icm/docs/nearby-services.md` | edit | `Recommends: libopus0`; walkie-talkie |

**Edit instructions**

1. `gd_voice`: `dlopen("libopus.so.0")` once; `bool gd_voice_available(void)`; encoder and decoder for 16 kHz, mono, 320 samples, application `VOIP` (2048), bitrate 24000 through `opus_encoder_ctl` with request 4002, called through a variadic function pointer. `int gd_voice_encode(enc, block, out, 400)`, `bool gd_voice_decode(dec, data, len, block)`; both false or 0 on error. `gd_voice_test_off(bool)` for tests.
2. Wire: kind `0x31`, `[2 bytes number][1 to 400 bytes Opus]`, the same count as `0x30`. `"codecs":["opus"]` in the arguments of `join` and `invite` and in the answers to them; absent means PCM only.
3. The owner tells every member `{"t":"codec","name":"opus"}` or `"pcm"` whenever it changes and to each new member right after `members`. `opus` only while every member and the owner itself have it. A member whose ability changes says `{"t":"codecs","list":["opus"]}` or an empty list, and the owner decides anew. Speakers send what was said last, `pcm` before that.
4. Everybody takes both kinds at any time. A new speaker gets a fresh decoder, in `gd_walkie_set_floor`. A packet that cannot be decoded is dropped, and the jitter buffer fills the gap. The owner passes packets on as they are, but `0x31` never to a member without Opus.
5. If encoding fails in the middle of a talk, this block goes out as `0x30`.
6. Tests: 1 s of a 440 Hz tone comes back with at least half its loudness and packets under 120 bytes on average, skipped with a message when the library is missing; three members with Opus talk with `0x31`; one without joins → `pcm` for all, it leaves → `opus` again; an empty `codecs` → `pcm`; packets of 401 and 0 bytes are ignored.

**Do not touch**

- `shared/TailOpus.*` (can only encode), `gd_av*.c`

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -j4 -R '^(test_voice|test_walkie|test_walkie_room)$'
! ldd linux/build-headless/ghostdesk-cli | grep opus
```

Pass when: every command exits 0 and `ctest` reports 3 tests, 0 failed.

**Line cap and boundaries**

- `gd_voice.c` ~140, `gd_walkie.c` ~400, `gd_walkie_channel.c` ~330.

**Context Sync and rollback**

- Sync: `icm/docs/nearby-services.md`, `linux/CONTEXT.md`.
- Rollback: revert this commit.

## Slice 52 — Voice: Opus on Android

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `android/app/src/main/java/com/ghostdesk/android/walkie/WalkieCodec.kt` | create | `WalkieCodec`, `AndroidWalkieCodec`, `opusHead`, `third` |
| `android/app/src/main/java/com/ghostdesk/android/walkie/WalkieService.kt`, `android/app/src/main/java/com/ghostdesk/android/walkie/WalkieLine.kt` | edit | as slice 51 |
| `android/app/src/main/java/com/ghostdesk/android/nearby/NearbyHub.kt` | edit | passes the codec |
| `android/app/src/test/java/com/ghostdesk/android/WalkieTest.kt` | edit | with a test codec |
| `android/app/src/androidTest/java/com/ghostdesk/android/WalkieCodecTest.kt` | create | the real one |

Read only: `linux/src/services/gd_voice.h`, `icm/docs/nearby-services.md`.

**Edit instructions**

1. `interface WalkieCodec { val available: Boolean; fun encode(seq: Int, block: ShortArray): List<Pair<Int, ByteArray>>; fun decode(seq: Int, data: ByteArray): List<Pair<Int, ShortArray>>; fun fresh(); fun close() }`. A call may return nothing or several: `MediaCodec` answers later. The number travels as time, `seq * 20000` µs.
2. `available`: Android 10 or newer and `MediaCodecList` has an encoder for `audio/opus`. Encoder: 16000 Hz, mono, 24000 bit/s, input 640 bytes. Buffers with `BUFFER_FLAG_CODEC_CONFIG` are skipped.
3. Decoder: `csd-0` is `OpusHead`, version 1, 1 channel, pre-skip 0, 16000, gain 0, family 0 (19 bytes, little-endian); `csd-1` eight bytes 0; `csd-2` 80000000 ns as eight bytes. It gives 48 kHz, on some phones in stereo: read both from the output format, mix to mono, take the mean of every three samples, and cut into blocks of 320.
4. Both work without waiting (`dequeue…(0)`), on the clock's thread. Created at the first talk or packet, closed when the channel is left. An exception closes the codec, logs its class name, and sound goes on as `0x30`; `available` stays false until the app starts again, and the owner is told by `{"t":"codecs","list":[]}`.
5. The rest as steps 2 to 5 of slice 51, with the same words and limits.
6. Tests: `opusHead` against 19 written bytes; `third` for mono and stereo; the three member cases of slice 51 with a test codec; on a device, 1 s of tone there and back.

**Do not touch**

- recording, focus and tones in `WalkieSound.kt`; no native library

**Verification**

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests 'com.ghostdesk.android.WalkieTest' :app:assembleDebug :app:compileDebugAndroidTestKotlin)
```

Pass when: exit 0. `WalkieCodecTest` runs on the Pixel 5 at the very end.

**Line cap and boundaries**

- `WalkieCodec.kt` ~210, `WalkieService.kt` ≤ 495; if more, `fromMember` and `fromOwner` move to `WalkiePackets.kt`.

**Context Sync and rollback**

- Sync: `android/CONTEXT.md`.
- Rollback: revert this commit; Linux then falls back to PCM with this phone.

## Slice 53 — Linux: no disk or camera work under the big lock

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/src/services/gd_share_internal.h` | edit | `link_t.io` |
| `linux/src/services/gd_share.c` | edit | `serve`, `list`, `start_get`, `start_put`, `from_visitor`, `on_packet`, `on_close`, `tick_main`, `gd_share_new`, `destroy` |
| `linux/src/services/gd_share_serve.c` | create | the sharing side, moved |
| `linux/src/services/gd_share_fs.h`, `linux/src/services/gd_share_fs.c` | edit | `gd_share_delete`, `walk` |
| `linux/src/services/gd_av_internal.h`, `linux/src/services/gd_av.c` | edit | `session_t.resizing`, `message`, `on_packet` |
| `linux/tests/test_share.c`, `linux/tests/test_share_fs.c`, `linux/tests/test_av.c`, `linux/CMakeLists.txt` | edit | below |

**Edit instructions**

1. Every `link_t` gets `pthread_mutex_t io`, which guards `r`, `upload`, `replace`, `share`, `out`, `put` and `moved_ms` and is held during its disk work. `f->mu` guards the shares, the places (`ch`, `device`, `offer`) and the visit. Order: `io` before `f->mu`, never the other way round, and `f->mu` never during disk work of a link.
2. `on_packet` for a visitor: find the link under `f->mu`, release it, take `io`, work. A channel has one thread, so its link cannot go meanwhile. `serve` checks the permission under `f->mu` and copies `s->path` and `s->id`; opens, lists, deletes without it; then checks the permission again before it answers with content, else `permission`.
3. `gd_share_delete(root, rel, recursive, stop, user)`: `walk` asks `stop` at every 64th entry and ends with `permission`. `stop` checks the permission under `f->mu` and `f->stopping`.
4. `tick_main`: for each link `pthread_mutex_trylock(&l->io)`; busy ones are skipped in this round. `still` under `f->mu`, `gd_share_flow` without it. `on_close` takes `io`, then `f->mu`, then `forget`.
5. `gd_av`: at `size`, take the camera out of the session under the lock, set `resizing`, close and open without the lock, then put the new one in if the session still runs, else close it. Pictures that arrive meanwhile are dropped.
6. Tests with a hook that stops inside `gd_share_list` and `walk`: while one device waits there, another one lists, downloads and `gd_share_state` answers, each within 200 ms; a share taken away stops a running delete within 1 s; ten devices at once under ThreadSanitizer without a report. `test_av`: sound goes on during a slow camera change.

**Do not touch**

- `gd_share_visit.c`: this computer's own look into other folders keeps `f->mu`, for one 64 KiB block at most; the wire format

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
ctest --test-dir linux/build-full --output-on-failure -j4 -R '^(test_share|test_share_fs|test_av)$'
cmake -S linux -B linux/build-tsan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DGHOSTDESK_ENABLE_HUB_UI=OFF -DCMAKE_C_FLAGS=-fsanitize=thread && cmake --build linux/build-tsan --target test_share test_av && ctest --test-dir linux/build-tsan --output-on-failure -j2 -R '^(test_share|test_av)$'
```

Pass when: every command exits 0; 3 and 2 tests, 0 failed.

**Line cap and boundaries**

- `gd_share.c` ~280, `gd_share_serve.c` ~260. `linux/build-tsan` is ignored by git, else add it to `.gitignore`.

**Context Sync and rollback**

- Sync: `linux/CONTEXT.md`.
- Rollback: revert this commit.

## Slice 54 — Checks that cannot be missed

Facts of 2026-12-26: `minifyReleaseWithR8` passes. Lint has 12 errors that nobody sees, as `abortOnError` is off: 4 `NewApi` in `BluetoothPane.kt` (lines 100, 111, 141) and `RemoteScreen.kt` (100), 8 `RestrictedApi` for `dispatchKeyEvent` in `MainActivity.kt` and `ViewerActivity.kt`. `test_nearby_pairing` passed 12 of 12 runs, four at a time; the failure is rare.

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `linux/tests/test_nearby_pairing.c` | edit | `test_crossing` |
| `.github/workflows/ci.yml` | edit | jobs `android`, `tailrtc`; Windows tests |
| `android/app/build.gradle.kts` | edit | `lint` |
| `android/app/src/main/java/com/ghostdesk/android/ui/remote/BluetoothPane.kt`, `android/app/src/main/java/com/ghostdesk/android/ui/remote/RemoteScreen.kt` | edit | version checks |
| `android/app/src/main/java/com/ghostdesk/android/MainActivity.kt`, `android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerActivity.kt` | edit | `@SuppressLint("RestrictedApi")` |
| `icm/_rules/11-stack-adapters.md` | edit | commands |

**Edit instructions**

1. `test_crossing`: the request of the other device may arrive between "nothing runs" and our own start, and the answer "Another pairing is running" is then right. So the first one also starts with `tr_nearby_pair_account` directly, and its refusal is accepted, when the pairing then ends as before. All assertions after it stay. The product code stays: it already clears `n->pair` in `tr_pairing_set_state`.
2. The Bluetooth controller needs Android 9. Give the functions in question `@RequiresApi(28)`, and call them only behind `Build.VERSION.SDK_INT >= 28`; below that the pane says "This needs Android 9 or newer."
3. `dispatchKeyEvent` is Android's own public function, restricted only in the library's class: suppress at these functions with that reason in a comment. Then `abortOnError = true`.
4. CI job `android`: Java 17, `./gradlew :app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8 --no-daemon`. No signing key there: these tasks sign nothing. If Gradle still asks for the key file, the check in `verifySigningKey` moves into its `doLast`; the key and its fingerprint are not touched.
5. CI job `tailrtc`: `libssl-dev`, `ninja-build`, the command of slice 41. Windows: configure with `-DGHOSTDESK_BUILD_TESTS=ON`, then `ctest --test-dir windows/build-x64 -C Release --output-on-failure`. A Windows test that already fails on `main` is listed in the verdict, and the step gets `continue-on-error: true` with that name in a comment, not a silent skip.

**Do not touch**

- `release.yml`, the keystore, any assertion of a pairing test

**Verification**

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full
ctest --test-dir linux/build-full --output-on-failure -j4 --repeat until-fail:3 -R '^test_nearby_pairing$'
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:lintDebug :app:minifyReleaseWithR8)
python3 -c "import yaml; yaml.safe_load(open('.github/workflows/ci.yml'))"
```

Pass when: every command exits 0.

**Line cap and boundaries**

- `ci.yml` ~125.

**Context Sync and rollback**

- Sync: `icm/_rules/11-stack-adapters.md`.
- Rollback: revert this commit.

## Slice 55 — Site, catalog, contexts, history

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `icm/docs/features.md`, `icm/docs/site-coverage.json` | edit | eight new entries, changed ones, QR removed |
| `site/index.html`, `site/features.html` | edit / create | `#next`; the details |
| `icm/docs/history.md`, `icm/docs/roadmap-todos.md` | edit | one line; 2.1.0, 2.2.0, later speed work |
| `linux/CONTEXT.md`, `android/CONTEXT.md`, `web/CONTEXT.md`, `tests/CONTEXT.md`, `AGENTS.md` | edit | final state |
| `icm/_rules/11-stack-adapters.md`, `README.md`, `icm/docs/nearby-sharing-draft.md` | edit | routes, files, limits; first steps |
| `.blocks/nearby-e2e.py`, `.blocks/live-fps.py` | edit | drop `--no-qr` |

Read only: `icm/docs/nearby-services.md`, `icm/docs/no-network-plan.md`, `icm/docs/cast-and-tv-plan.md`.

**Edit instructions**

1. New entries with all six fields of `icm/_rules/12-feature-catalog.md`, status `beta`: Friends, Chat, Remote Control, Bluetooth Controller, Walkie-Talkie, Shared Folders, Speaker Microphone and Webcam, Casting to a Browser (from Linux, by command only). Android TV and casting from a phone are not named as existing. Changed: Virtual Gamepad, Direct Network & Tailscale Access, Headless CLI Daemon, Native Android Companion App, Nearby Devices & Direct Sharing.
2. "Tested" names only what a command in this run proved. Everything with Bluetooth, microphones, cameras or two real devices is "not tried on real devices yet".
3. Site: features into `#next`, link to `features.html`, no sentence about scanning. `index.html` is at 481 of 500 lines, which is why the details have their own page.
4. `roadmap-todos.md`: 2.1.0 without a shared network, then 2.2.0 casting and Android TV, then "Streaming speed": measure from screen to screen, then forward error correction and shorter buffers. Remove what is done.
5. `AGENTS.md` stays under 60 lines, `11-stack-adapters.md` under 200: nearby rows move to `icm/docs/nearby-services.md`.

**Do not touch**

- version numbers on the site — the final step does that

**Verification**

```bash
node --experimental-default-type=module --test tests/site.test.mjs tests/version.test.mjs
python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py
! grep -rniE "scan (the|a) qr|qr code" site README.md AGENTS.md android/CONTEXT.md linux/CONTEXT.md
```

Pass when: every command exits 0. The site version test fails today, as the last release is not on the site yet; this slice makes it pass.

**Line cap and boundaries**

- `features.html` ~320 lines, same styles as `index.html`.

**Context Sync and rollback**

- Sync: this slice is the Context Sync.
- Rollback: revert this commit.

## Full check — once, in `04-verify`

Not a slice. After slice 55 a fresh subagent runs `icm/specs/04-verify/CONTEXT.md`: every suite of
`icm/_rules/11-stack-adapters.md` once (web, Linux full and headless, mDNS isolated, TailRTC, Android with a release
build), suites that do not depend on each other at the same time, one list of findings, Context Sync, archive.

## Final gated step (irreversible — asked again before step 1)

The approval of 2026-12-25 to ship without a stop was for the plan before this revision. The owner has since asked
to stop after planning, so this step needs a new yes.

- [ ] 1. Commit and push `/home/faycal/Documents/icm-template` to `main`.
- [ ] 2. Commit and push GhostDesk to `main`; wait until CI is green, Windows build included.
- [ ] 3. Pixel 5 connected: the list below with a debug build and a local `.deb`. A finding is repaired and checked before step 4.
- [ ] 4. Site to 2.0.0 (`#next` moves into "What's new"), tag `v2.0.0`, one release; wait until Release and Pages are green.
- [ ] 5. Update GhostDesk on this computer; `ghostdesk status` shows 2.0.0, and `systemctl --user status app-ghostdesk.service` is active.

The physical test comes last, but before the tag: a released version cannot be taken back.

**With the Pixel 5 and this computer, about 20 minutes**

1. Stutter, first the cause: 1.10.0 on this computer, same Wi-Fi, 2 minutes of a moving picture; note path, ping, loss, dropped frames. Then 2.0.0 the same way. Pass: path "Local network", under 1 % dropped frames, no "Slow connection". If 2.0.0 still stutters, switch slice 40 and slice 41 back one at a time and report which one matters.
2. The same with Tailscale on at both ends, then on 4G with Wi-Fi off.
3. KDE: allow once; then restart the service, switch off and on in the panel, `ghostdesk up` in Konsole, log out and in. No further window.
4. One card for this computer; a tap opens the local address at home and Tailscale on 4G.
5. Chat both ways; after 15 s no notification stays. Files both ways.
6. Remote, trackpad, typing, gamepad; the phone as Bluetooth controller.
7. Walkie-talkie for a minute with the screen off, on Wi-Fi and on 4G; `WalkieCodecTest` on the phone.
8. A shared folder at each level. Phone as webcam upright and sideways, as microphone, as speaker.
9. `ghostdesk cast` of a file to a browser, with the tab in the background for 2 minutes.

## Risks

- **The cause of the stutter is not proven yet.** Picture code changed last in 1.5.1. The plan repairs four faults found by
  reading that fit "good on 4G, bad on the LAN". Test 1 compares before and after and names the part that matters.
- **Moving the service.** A computer that updates itself from 1.10 changes units while running (slice 44, step 3). If that
  fails, the old unit goes on; the next `ghostdesk up` repairs it. KDE asks one last time under the new name.
- **Pre-approval in KDE** gives the right to every program that runs under the name `ghostdesk`. Hence a question, never a default without a terminal.
- **LAN path for Tailscale viewers** opens one UDP port per session to the local network. Keys from the signed-in offer still decide.
- **Voice codec on phones** differs between makers. Any failure falls back to uncompressed sound.
- **Security surface.** Devices can type, read folders and use microphones. Rights are decided at the device that is used,
  by relation (C2), with a notice while in use and tests for every refusal.
- **Compatibility.** 1.10 devices keep pairing, files and control with 2.0; new services tell them to update.
- **Rollback.** One commit per slice. After the release: install 1.10.0 again; `systemctl --user disable app-ghostdesk.service` first.
