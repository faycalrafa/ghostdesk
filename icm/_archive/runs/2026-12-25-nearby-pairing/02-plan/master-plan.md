# Master plan — pairing for nearby sharing

- Run slug: `nearby-pairing`
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: approved by the owner on 2026-12-25, including release and install of 1.9.0

## Goal

Trust between two device keys, made by comparing a number or by a passkey, used only to skip the question before a transfer.

## Contract additions

All messages use the frames and TLS connection of the existing contract. A and B are the asker and the asked; `idA`, `idB` are the 32 hex
characters of the ids from the certificates. `H` is SHA-256, `|` joins bytes, hex is lowercase. Unknown fields are ignored, wrong ones
answered with `refuse` / `invalid`. Each step waits 10 s, people 60 s. Version 1.8 answers the first message with `refuse` / `invalid`.

**Compare**

1. A: `{"v":1,"type":"pair","name","device","method":"compare","commit":hex H("ghostdesk-commit" | idA | idB | nA)}`, `nA` 32 random bytes.
2. B: `{"type":"nonce","nonce":hex nB}`. Nothing is shown yet.
3. A: `{"type":"reveal","nonce":hex nA}`. B checks the commit, else `refuse` / `invalid`.
4. Number: the first 8 bytes of `H("ghostdesk-number" | idA | idB | nA | nB)` as a big-endian integer, modulo 1,000,000, six digits, shown `123 456`.
5. Each side sends `{"type":"confirm"}` when its owner confirms, or `{"type":"refuse","reason":"declined"}`. Each stores the other only after it
   has sent and received `confirm`.

**Passkey (SRP-6a)** with the 3072-bit group of RFC 5054, `g` = 5, `PAD` to 384 bytes, `k = H(N | PAD(g))`,
`x` = PBKDF2-HMAC-SHA256(passkey as NFC UTF-8, salt, 600000 rounds, 32 bytes), `v = g^x`.

1. A: as above with `"method":"passkey","a":hex PAD(A)`.
2. B: `{"type":"challenge","salt":hex 16 bytes,"b":hex PAD(B)}`, or `refuse` with `nopasskey` or `limit`.
3. A: `{"type":"proof","proof":hex M1}`, `u = H(PAD(A) | PAD(B))`, `K = H(PAD(S))`, `M1 = H("ghostdesk-m1" | idA | idB | salt | PAD(A) | PAD(B) | K)`.
4. B: compares in constant time. Wrong: `refuse` / `passkey`. Right: stores A and sends `{"type":"paired","proof":hex M2}`,
   `M2 = H("ghostdesk-m2" | idA | idB | M1 | K)`. A stores B only when M2 is right.

Either side ends when `A mod N`, `B mod N` or `u` is 0. A challenge that is not followed by a right proof counts as a wrong attempt, whatever the reason.
Secrets are wiped after use where the language allows. New random `a`, `b`, nonces for each attempt.

**Passkey text**, the same on both platforms: 6 to 64 Unicode code points, no control characters, and none of U+0300–U+036F after composing (Linux has no
library to compose, so it refuses them as typed; Android composes to NFC first). Shown when refused: `This passkey contains an accent that not every device
can type. Choose another character.` A damaged `nearby.json` means `nobody`; a 65th device is refused with `Remove a paired device first.`

**New reasons:** `nopasskey`, `passkey`. **Offers** from a stored id skip the question; everything else about them stays.

**Local routes** (`/api/nearby`, local-only as today): GET adds `"who":"everyone"|"paired"|"nobody"`, `"passkey":bool`, `paired` on each device,
`"pairedDevices":[{id,code,name,type,since}]` and `"pairing":{id,peerId,code,name,type,incoming,state,number,reason}` or null (states `connecting`,
`compare`, `confirmed`, `paired`, `failed`). POST `/pair` `{id[,passkey]}`, `/pair-answer` `{pairing,accept}`, `/unpair` `{id}`, `/who` `{who}`, `/passkey` `{passkey|null}`.
`/visible` keeps working. The passkey travels only in these two bodies on loopback, is wiped after use and never logged.

## Slice checklist

- [x] Slice 1 — Linux pairing arithmetic and storage
- [x] Slice 2 — Linux pairing over the network
- [x] Slice 3 — Linux routes, commands and notifications
- [x] Slice 4 — Linux panel and menu
- [x] Slice 5 — Android arithmetic, storage and protocol
- [x] Slice 6 — Android screens
- [x] Slice 7 — docs, site and version
- [x] Slice 8 — fixes from the security review

Verification **L**, two commands that may run side by side:

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j8 -E '^test_mdns$' < /dev/null
```

```bash
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless && python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli
```

L passes on `100% tests passed` and `"ok": true`. Verification **A** passes on `BUILD SUCCESSFUL`:

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug)
```

Slices 1–3 run their new tests under ASan/UBSan and TSan too. **Caps** for all: C files under 450 lines, Kotlin under 350; split by topic.
**Rollback** for all: `git checkout --` the listed files and delete the new ones.

## Slice 1 — Linux pairing arithmetic and storage

| Path | Action | Symbols |
|---|---|---|
| `linux/src/nearby/tr_nearby_srp.{h,c}` | create | verifier, A and B sides, M1, M2, over OpenSSL `BN_` with constant-time exponentiation |
| `linux/src/nearby/tr_nearby_number.{h,c}` | create | commit, check, number |
| `linux/src/nearby/tr_nearby_trust.{h,c}` | create | load, add, remove, find, list; `who`; passkey verifier |
| `linux/tests/test_nearby_srp.c`, `test_nearby_trust.c`, `tests/fixtures/nearby-pairing.json`, `linux/CMakeLists.txt` | create, edit | cases below |

1. Files in the settings folder, mode 0600, written atomically with `tr_settings_write_atomic_0600`: `nearby-paired.json` (`[{id,name,type,since}]`),
   `nearby-passkey.json` (`{salt,verifier}`), and `who` beside `visible` in `nearby.json`; an old file with only `visible` means `everyone` or `nobody`.
2. A damaged paired file is renamed with `.damaged`, trusts nobody and is reported once on stderr. The store is safe from any thread.
3. The fixture holds fixed inputs and every intermediate value for both methods, computed by a separate Python script using only the
   standard library, kept as a block `.blocks/pairing-vectors.py` that regenerates and compares them. RFC 5054's own group constant is checked.
4. Tests: fixture, wrong passkey, zero values, non-ASCII passkey, 6 and 64 characters, damaged and foreign files, 64 devices, two threads.

**Do not touch** — wire, receive, send. **Verification** — L.

## Slice 2 — Linux pairing over the network

| Path | Action | Symbols |
|---|---|---|
| `linux/src/nearby/tr_nearby_wire.{h,c}` (split a `tr_nearby_wire_pair.c`) | edit, create | pairing messages, reasons |
| `linux/src/nearby/tr_nearby_pair.c` | create | both sides of both methods |
| `linux/src/nearby/tr_nearby.{h,c}`, `tr_nearby_receive.c`, `tr_nearby_send.c`, `tr_nearby_guard.{h,c}`, `tr_nearby_tailnet.c` | edit | see below |
| `linux/tests/test_nearby_pairing.c`, `linux/CMakeLists.txt` | create, edit | cases below |

1. `tr_nearby_pair(n, device_id, passkey or NULL, out id)`, `tr_nearby_pair_answer`, `tr_nearby_pair_cancel`, `tr_nearby_pairing(n, out)`, callback `on_pairing`.
   One pairing at a time per device, in or out; another gets `busy`. When both ask each other at once, the one with the smaller id stays the asker.
2. The asked side shows nothing before the reveal is checked. A refused or timed out number is a strike for the address, as for offers.
3. Passkey pause: five wrong attempts in ten minutes over all addresses, kept in memory, tested with a test clock.
4. The route is chosen as for sending. The id must be the listed one. Being hidden refuses with `hidden`; `paired` refuses unknown ids with `hidden`
   for offers, pairing and hello.
5. An offer from a stored id becomes active at once. It does not take one of the three waiting places, but keeps all other limits. A blocked address
   with a trusted key is not blocked. Removing a device while it sends lets that transfer end.
6. Tests: both methods, both directions, a relay in the middle (the numbers differ; the passkey fails), one-sided confirm, timeouts, refusal, lost connection at each
   step, simultaneous requests, pause, `who`, direct offers, removal, 10,000 random frames.

**Do not touch** — host routes, panel. **Verification** — L.

## Slice 3 — Linux routes, commands and notifications

| Path | Action | Symbols |
|---|---|---|
| `linux/src/host/tr_host_nearby.c` (split off `tr_host_nearby_pair.c`) | edit, create | routes above |
| `linux/src/cli_nearby.c` (split off `cli_nearby_pair.c`) | edit, create | `ghostdesk nearby pair <name or code> [--passkey]`, `unpair <name or code>`, `passkey set\|remove`, `who everyone\|paired\|nobody`; `on` and `off` stay |
| `linux/src/nearby/tr_nearby_notify.c`, `tr_nearby_text.{h,c}` | edit | number with `They match` / `Refuse`; `<name> is now paired` with `Remove`; direct transfers with `Cancel` |
| `.blocks/nearby-e2e.py`, tests | edit | both methods, a direct file, removal, `who`, access rules of every new route |

1. A passkey is typed twice without echo when set, once when used, from the terminal or standard input, never as an argument.
2. Prompts start with a fixed heading (`Pair with a nearby device?`), then the number, the code, then the quoted name, as for requests.
3. New routes have the same local-only check as the others; their body never appears in a log or an error.
4. With `who` = `paired`, the local network announcement carries the name `GhostDesk` instead of this device's own (edit `tr_nearby.c` and
   `tr_nearby_devices.c` for this). A paired device is always listed, asked about and announced under the name stored when pairing, on both platforms, so
   a paired device behind that announcement keeps its name, and nobody can rename themselves into another one after pairing.

**Do not touch** — remote control routes. **Verification** — L.

## Slice 4 — Linux panel and menu

| Path | Action | Symbols |
|---|---|---|
| `linux/src/panel/tr_panel_nearby.c`, `tr_panel_nearby_view.c`, new `tr_panel_pairing.{h,c}` | edit, create | rows, prompt, passkey field, list of paired devices, three-way setting |
| `linux/src/panel/tr_panel_events.c`, `tr_panel_layout.c`, `tr_panel_internal.h`, `tr_panel_state.h` | edit | hits and text entry, reusing the panel's existing editing if there is any |
| `linux/src/nearby/tr_nearby_menu.c` | edit | paired first, ` · Paired` |
| `linux/tests/test_panel_nearby.c`, `test_nearby_menu.c` | edit | parsing, hits, sizes |

Also edited, as the slice cannot work without them: `linux/CMakeLists.txt`, `tr_panel_view.h`, `tr_panel_render.c`, `tr_panel_wayland.c`,
`linux/src/nearby/tr_nearby.h` and `tr_nearby_devices.c` (field `paired`). Typing uses the keyboard layout through `libxkbcommon`, loaded at run time and already a
dependency of the `.deb`; without it the panel points to `ghostdesk nearby passkey set`. The panel has only a dark palette, so pictures are dark only.

1. A device row gets `Pair`, or `Paired`. Pairing opens a small sheet in the panel: number and `They match` / `Cancel`, and `Use their passkey`.
2. `Paired devices` lists them with `Remove`, asking once. `Set a passkey` / `Change` / `Remove` beside it. Typed characters show as dots.
3. Pictures at 380 and 460 px, looked at for overlap. Reachable with the keyboard as far as the panel is today.

**Do not touch** — sessions, updates. **Verification** — L and the pictures.

## Slice 5 — Android arithmetic, storage and protocol

| Path (in `nearby/`) | Action | Symbols |
|---|---|---|
| `NearbySrp.kt`, `NearbyNumber.kt`, `NearbyTrust.kt`, `NearbyPairing.kt` | create | as on Linux, over `BigInteger` |
| `NearbyWire.kt`, `NearbyReceive.kt`, `NearbyTransfer.kt`, `NearbyHub.kt`, `NearbyGuard.kt`, `NearbyNotifications.kt` | edit | as slices 2 and 3 |
| `data/` settings | edit | `nearbyVisible` becomes `who`, with the old value kept |
| tests, `NearbyInteropTest.kt`, `.blocks/nearby-e2e.py` | create, edit | shared fixture; both methods both ways with the Linux host |

1. Paired devices and the verifier are files in the app's private storage, left out of backups and device transfers.
2. PBKDF2 and the exponentiations run off the main thread. Pairing ends when the app leaves the screen, except when it waits in a notification with
   `Receive in the background` on.
3. Direct transfers start without a dialog and show a notification with `Cancel`.
4. Follow "For Slice 5" and "After slice 3" in `icm/specs/03-implement/output/changes.md` (choices the Linux side made), and point 4 of slice 3.

**Do not touch** — screens, remote control. **Verification** — A, `nearby-e2e.py --android`.

## Slice 6 — Android screens

| Path | Action |
|---|---|
| `ui/nearby/NearbySection.kt`, new `ui/nearby/PairingDialog.kt`, `PairedDevices.kt`, `ui/share/ShareTargetDialog.kt`, `ui/settings/SettingsSheet.kt`, `ui/hub/HubViewModel.kt`, `MainActivity.kt` | edit, create |
| `NearbyScreensTest.kt`, `androidTest/.../NearbyDialogTest.kt` | edit |

1. The same words and order as in the panel. The number dialog uses the protection against covering windows and double taps of the request dialog.
   A request to pair never replaces another on screen, not even a failed one (see slice 4 in `changes.md`). A new passkey is typed twice.
2. Settings: three-way `Who can reach this phone`, `Passkey`, `Paired devices`. Passkey fields are hidden, not learned by the keyboard, not in screenshots.
3. Sizes, font scale 200 %, TalkBack labels, light and dark.

**Do not touch** — viewer. **Verification** — A, `:app:assembleRelease`, `connectedDebugAndroidTest` with only `com.ghostdesk.android.debug`.

## Slice 7 — docs, site and version

As in the last run: 1.9.0, versionCode 12, module contexts, `11-stack-adapters.md`, `features.md`, draft, roadmap, history, README, the site's `#next`
section with `data-after="1.8.0"`: `Pair your devices.` / `Compare a number or type a passkey you choose, and files go straight through.`

**Verification** — L, A, all JS tests, `links.py`, `check_caps.py`, `check_icm.py`.

## Slice 8 — fixes from the security review (2026-12-25)

Files: `linux/src/nearby/tr_nearby_{pair,guard,receive,trust,notify_pair,text}.{h,c}`, `tr_nearby.{h,c}`, `linux/src/panel/tr_panel_pairing*.c`, `linux/src/cli_nearby_pair.c`,
`android/.../nearby/{NearbyReceive,NearbyPairer,NearbyPairing,NearbyTrust,NearbyGuard,NearbyListener,NearbyNotifications,NearbyHub}.kt`, `android/.../ui/nearby/*.kt`, their tests, `icm/docs/features.md`.

1. Android: a blocked address does not stop a paired device, as on Linux.
2. The owner's latest decision counts. Storing a device paired by passkey happens in one step under the trust lock, only while the verifier is the one that the
   attempt used. Linux: `take_place` and the moment before storing recheck who may reach this device (`hidden`), and `tr_nearby_set_who` ends an incoming
   pairing that the new choice does not allow.
3. When all places for connections are taken, the oldest one from an unpaired device that has not finished its first message gives way to a new one, except for one from the same
   address as the newcomer beyond its three. A connection with a running transfer, waiting request or pairing never gives way. Both platforms.
4. A wrong or abandoned passkey attempt is also a strike for its address. The pause doubles each time it follows within a day, up to 24 hours, and starts again at ten
   minutes after a day without one or after the passkey was changed. The owner is told once when it starts: `Someone typed a wrong passkey several times. Pairing by passkey is paused.`
   Refused when setting: one character repeated, a run such as `123456` or `abcdef` up or down, with `This passkey is too easy to guess.`
5. An incoming device paired by passkey is also shown in the open app and the open panel, with its code, name and `Remove`.
6. Removing a device while a passkey is set adds: `It can pair again with your passkey. Change that too to keep it out.`
7. Tests for each, failing without the fix; the reviewer's cases are in `/tmp/claude-1000/s/033901568770/scratchpad/review9`.

**Verification** — L, A, `nearby-e2e.py --android`, sanitizers on the nearby tests.

## Final gated step (approved by the owner on 2026-12-25)

- [x] Independent security review of slices 1–6; every serious finding fixed. (Second review 2026-12-25: nothing serious; two low findings fixed, see `changes.md`.)
- [x] Hand test between the Pixel 5 and this computer. — Skipped by the owner on 2026-12-25 ("Skip hand test, release"); not done.
- [x] Site, commit, push, tag `v1.9.0`, watch the workflows, update the desktop and the phone.

## Risks

- **Trust skips the question.** A paired phone in wrong hands can send files. Removing it takes one action.
- **Own code for a known protocol.** SRP is written twice; shared vectors from a third implementation and the relay tests guard against mistakes.
