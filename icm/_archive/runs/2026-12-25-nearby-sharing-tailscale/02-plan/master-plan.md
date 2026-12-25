# Master plan — nearby sharing over Tailscale

- Run slug: `nearby-sharing-tailscale`
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: approved by the owner on 2026-12-25, including release and install of 1.8.0

## Goal

Find devices on the same Tailscale network by asking them directly, and use whichever address works.

## Inputs read

- `icm/_rules/02`, `05`, `07`, `08`, `11`; the archived step 1 contract (historical)
- `linux/src/nearby/tr_nearby.{h,c}`, `tr_nearby_{guard,devices,receive,send,wire}.c`, `linux/src/tr_tailscale.{h,c}`
- `android/.../nearby/{NearbyGuard,NearbyHub,NearbyReceive,NearbyTransfer,NearbyWire,NearbyDiscovery}.kt`
- `.blocks/nearby-e2e.py`, `linux/tests/test_nearby*.c`

## Checked on the real devices while planning (2026-12-24)

- The phone connected to the computer's port 7445 over Tailscale. In the other direction the phone's Tailscale address
  answered and refused, because its port is closed while GhostDesk is not open.
- `tailscale status --json` lists this network's devices with system and online state. Some belong to another person.
- Not proven: an Android app's listener accepting a connection that arrives through the VPN. Slice 3 starts with that.

## Contract additions

**Hello.** After the TLS handshake of the existing contract, a client may send, instead of an offer,
`{"v":1,"type":"hello","name":string,"device":"desktop"|"phone","port":integer}`. `name`, `device` and `port` are left out by a
hidden device. The answer is `{"type":"hello","name":string,"device":string}`, then both close. Limits: name 1–63 bytes as in
an offer, port 1–65535, 10 s in all. The asker takes the id from the certificate. The answerer lists the asker at its source
address and `port` only when all three fields are present. Version 1.7 answers `refuse` / `invalid`, which means: not listed.

**Tailnet.** `{own IPv4, peers: [{IPv4, is_phone}]}`; own address inside 100.64.0.0/10. A connection counts as Tailscale when the
peer is inside 100.64.0.0/10 and the socket's local address equals the own address.

**Routes of a device.** Up to two: `lan` (as today) and `tailnet`. Each has address, port and when it was last known to work.
A device is listed while it has one. Connecting tries `lan` for 2 s, then `tailnet` for 5 s; the id must match on each.

## Slice checklist

- [x] Slice 1 — Linux answers hello and accepts Tailscale
- [x] Slice 2 — Linux asks devices, uses both routes
- [x] Slice 3 — Android hello, routes and rules
- [x] Slice 4 — Android labels and saved computers
- [x] Slice 6 — file manager menu (before slice 5)
- [x] Slice 7 — fixes from the security review
- [x] Slice 5 — docs, site and version

Verification **L** (each line may run beside the other):

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$' < /dev/null
```

```bash
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless && python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli
```

L passes when CTest prints `100% tests passed` and the block prints `"ok": true`. Verification **A**, pass on `BUILD SUCCESSFUL`:

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug)
```

Slices 1–3 also run the nearby tests once under ASan/UBSan and TSan (Linux) before they count as passed.

## Slice 1 — Linux answers hello and accepts Tailscale

| Path | Action | Symbols |
|---|---|---|
| `linux/src/nearby/tr_nearby_wire.{h,c}` | edit | `tr_nearby_hello_t`, `tr_nearby_hello_parse`, `tr_nearby_hello_build`, `tr_nearby_message_type` |
| `linux/src/nearby/tr_nearby_guard.{h,c}` | edit | `tr_nearby_tailnet_t`, `tr_nearby_is_tailnet` |
| `linux/src/nearby/tr_nearby.h`, `tr_nearby.c` | edit | config callback `bool (*tailnet)(void *user, tr_nearby_tailnet_t *out)`; field `own_tailnet_ip` |
| `linux/src/nearby/tr_nearby_receive.c` | edit | `may_connect`, `handle`, new `answer_hello` |
| `linux/tests/test_nearby_wire.c`, new `test_nearby_tailnet.c`, `linux/CMakeLists.txt`, `tests/fixtures/nearby-hello.json` | edit, create | cases below |

1. Parse and build hello with the same strictness as offers: UTF-8, control characters replaced, integers only. The shared
   fixture holds one full and one anonymous hello.
2. `tr_nearby_is_tailnet(peer, local, own)` implements the contract. `may_connect` accepts today's rule or this one; it reads the
   local address with `getsockname` on the accepted socket. Without a known own address nothing from 100.64/10 is accepted.
3. `handle` branches on the message type before the offer checks. `answer_hello`: hidden → `refuse` `hidden`; else reply
   with name and type, then hand a complete asker to the device list (slice 2 stores it; here a function that drops it).
   A hello never adds a strike, a prompt or a transfer, and is refused with `limit` for a blocked address.
4. Tests use a fake `tailnet` callback with own address 127.0.0.2 through a test hook that widens the range: answered, anonymous,
   hidden, blocked, wrong local address, 100.64/10 arriving elsewhere, 10,000 random frames, and an offer over it.

**Do not touch** — identity, saving, `tr_tailscale.c`. **Caps** — every file under 450 lines. **Verification** — L.
**Rollback** — `git checkout -- linux tests` and delete the new files.

## Slice 2 — Linux asks devices, uses both routes

| Path | Action | Symbols |
|---|---|---|
| `linux/src/nearby/tr_nearby_tailnet.c` | create | `tr_nearby_tailnet_main`, `ask_one` |
| `linux/src/nearby/tr_nearby_devices.c`, `tr_nearby.h` | edit | `tr_nearby_route_t`, `routes[2]` in `tr_nearby_seen_t`, `tr_nearby_heard`, field `via_tailnet` in `tr_nearby_device_t` and `tr_nearby_transfer_t` |
| `linux/src/nearby/tr_nearby_send.c` | edit | connect step of the send job |
| `linux/src/host/tr_host_nearby.c` | edit | `tailnet` callback over `tr_tailscale_query`; JSON `"via":"lan"\|"tailscale"`; `tr_nearby_looking()` on GET |
| `linux/src/nearby/tr_nearby_notify.c`, `linux/src/cli_nearby.c`, `linux/src/panel/tr_panel_nearby.c` | edit | ` · Tailscale` after the code |
| `linux/tests/test_nearby_tailnet.c`, `test_panel_nearby.c`, `test_nearby_notify.c` | edit | cases below |

1. One thread reads the tailnet every 30 s, or every 10 s while someone looked during the last 30 s. It skips peers that
   are offline, on systems other than Linux and Android, or this computer. Four peers at a time, 5 s each.
2. A peer that does not answer is asked again after 10 s while someone looks; otherwise computers after 60 s, phones
   after 5 minutes. Listed Tailscale routes are checked by a new hello at the same pace, and dropped after two misses.
3. The device list keeps today's rules for the `lan` route. The `tailnet` route changes only through an answered hello made by this
   computer, or a hello received from that address. At most 8 devices per address and 64 in all, both routes counted.
4. Sending follows "Routes of a device". A wrong identity on one route tries the other; the reported reason is `identity` only
   if no route had the right one. Once the offer is written there is no second try.
5. Losing Tailscale, or a changed own address, drops all `tailnet` routes. The thread stops within 1 s on shutdown.
6. Tests: two addresses give one entry; `lan` refused, silent and with a wrong identity each fall back; anonymous asker is not
   listed; pace with a test clock; tailnet lost; panel, command line and notification texts.

**Do not touch** — `/api/peers`, `tr_tailscale.c`, mDNS. **Caps** — files under 450 lines, split by topic. **Verification** — L.
**Rollback** — `git checkout -- linux` and delete the new files.

## Slice 3 — Android hello, routes and rules

| Path (in `nearby/`) | Action | Symbols |
|---|---|---|
| `NearbyWire.kt` | edit | `NearbyHello`, message type |
| `NearbyTailnet.kt` | create | `ownTailnetAddress`, `NearbyTailnet` (asks computers, keeps callers) |
| `NearbyGuard.kt`, `NearbyReceive.kt`, `NearbyHub.kt`, `NearbyTransfer.kt`, `NearbyDiscovery.kt` | edit | `enter(peer, local)`, hello answer, merged `devices`, `NearbyDevice.routes`, `sendFiles` over routes |
| `NearbyTailnetTest.kt`, `NearbyInteropTest.kt`, `.blocks/nearby-e2e.py` | create, edit | JVM tests; hello both ways with the Linux host |
| `androidTest/.../NearbyTailnetDeviceTest.kt` | create | device test |

1. First prove the open point on the Pixel 5 with the debug app: its listener accepts a connection from this computer to the
   phone's Tailscale address, and the local address is the phone's own. If not, stop.
2. The own address is the 100.64/10 address of a network with VPN transport, read from `LinkProperties`; none means no Tailscale.
3. While the app is open, ask each saved computer whose host is a 100.64/10 address or ends in `.ts.net`, on port 7445, at
   start, every 15 s until it answers and every 60 s after that. Names are resolved off the main thread.
4. A complete hello received over Tailscale lists the caller until two checks fail or the app closes. Nothing is stored.
5. The hub merges discovery and tailnet by id into one `NearbyDevice` with routes. Sending and falling back follow the contract.
6. Settings of the saved computers are read through the existing repository; its file format does not change.

**Do not touch** — `HostApiClient.kt`, `FileTransferService.kt`, screens. **Caps** — files under 350 lines.
**Verification** — A, `nearby-e2e.py --android`, and `connectedDebugAndroidTest` with only `com.ghostdesk.android.debug`.
**Rollback** — `git checkout -- android .blocks` and delete the new files.

## Slice 4 — Android labels and saved computers

| Path | Action | Symbols |
|---|---|---|
| `ui/nearby/NearbySection.kt`, `ui/share/ShareTargetDialog.kt`, `nearby/NearbyNotifications.kt` | edit | ` · Tailscale` after the code |
| `ui/hub/HubViewModel.kt`, `AppNav.kt`, `MainActivity.kt` | edit | `nearbyWithoutSaved` |
| `data/MachineRepository.kt`, `nearby/NearbyTailnet.kt`, other users of the repository | edit | one shared instance |
| `NearbyScreensTest.kt` | edit | cases below |

1. A nearby device is hidden when any of its routes equals the address of a saved computer, or its id was given by that
   saved computer's hello. This replaces today's comparison of one address.
2. The label appears only when the device has no `lan` route. On a request it says how the request arrived.
3. The empty text becomes `No devices found nearby` / `Devices must be on the same Wi-Fi or Tailscale network.`; the panel and the command
   line use the same words, changed here in `tr_panel_nearby.c` and `cli_nearby.c`.
4. The app holds one `MachineRepository`, given out by one function as `NearbyHub.settings` does for settings; `NearbyTailnet`, `HubViewModel` and
   every other user take it from there. A second instance could discard a save in progress. The file format does not change.
5. Tests: hiding by address, by id and by `.ts.net` name; the label with either and both routes; one shared repository, whose
   later additions `NearbyTailnet` sees.

**Do not touch** — the request dialog's order of lines, taken from the security reviews. **Caps** — files under 350 lines.
**Verification** — A and `:app:assembleRelease`; screenshots of the debug app, light and dark; L for the two texts.
**Rollback** — `git checkout --` the listed files.

## Slice 6 — file manager menu (runs before slice 5)

| Path | Action | Symbols |
|---|---|---|
| `linux/src/nearby/tr_nearby_menu.{h,c}` | create | `tr_nearby_menu_start`, `_stop`, `_update` (device list) |
| `linux/src/nearby/tr_nearby.{h,c}`, `tr_nearby_devices.c` | edit | config callback `on_devices`, called without the lock when the list changes |
| `linux/src/host/tr_host_nearby.c`, `linux/CMakeLists.txt` | edit | starts, feeds and stops the menu |
| `linux/src/nearby/tr_nearby_notify.c` | read, edit only if needed | a send that ends must be reported when no terminal follows it |
| `linux/tests/test_nearby_menu.c` | create | cases below |

1. KDE: `$XDG_DATA_HOME/kio/servicemenus/ghostdesk-send.desktop`, mode 0755 (KDE ignores a user's file that is not executable),
   `MimeType=application/octet-stream;` plus whatever makes it show for every file but not folders, `X-KDE-Submenu=Send to GhostDesk`,
   one action per device, `Exec="<ghostdesk>" send --to <code> -- %F`. Files only; the action ids are fixed words and numbers.
2. GNOME Files and Nemo: `$XDG_DATA_HOME/{nautilus,nemo}/scripts/Send to GhostDesk/<label>`, mode 0755, only where that file
   manager is installed. The script passes its arguments to the same command and holds no name.
3. Label: display name, then ` · Tailscale` where it applies; two equal labels also get the last code group. Names go through
   `tr_nearby_display_name`, then desktop-entry escaping (KDE) or replacing `/`, a leading dot and control characters (scripts).
4. Without devices: one entry `No devices found`, which opens the panel. Written atomically, only when the content changed, at most
   once a second. Removed when the host stops normally. Other files in those folders are never touched.
5. The command path is the installed `ghostdesk`, correct also after `ghostdesk update` replaced it (no ` (deleted)`). A host
   on a port other than 7442 adds `--port`. Test and `--port 0` hosts write no menu unless `XDG_DATA_HOME` is set for them.
6. Tests: hostile names (newline, `;`, `%`, quotes, `[Desktop Action`, `../`, 63 bytes of UTF-8), equal names, none, removal, unchanged
   content not rewritten, foreign files kept. Check the result with `desktop-file-validate` when present.

**Do not touch** — `cli_nearby.c` options, the user's real `~/.local/share` in tests. **Caps** — files under 450 lines.
**Verification** — L. **Rollback** — `git checkout -- linux` and delete the new files.

## Slice 7 — fixes from the security review (2026-12-25)

Files: `linux/src/nearby/tr_nearby_{menu,devices,tailnet,receive,guard}.{h,c}`, `tr_nearby.{h,c}`, `linux/src/tr_tailscale.{h,c}`, `linux/src/host/tr_host_nearby.c`,
`linux/src/cli_nearby.c`, `android/.../nearby/{NearbyTailnet,NearbyHub}.kt`, their tests, `linux/CMakeLists.txt`, `icm/docs/features.md`.

1. Menu: every label and script name ends with the whole device code (`Office PC · 1111-2222-3333-4444`, then ` · Tailscale`), always.
2. Android: Tailscale is a VPN network whose `LinkProperties` hold both an address in 100.64.0.0/10 and one in `fd7a:115c:a1e0::/48`.
3. Routes, on both platforms: a Tailscale route that answered recently stays. Another address may take its place only after the listed one
   has missed a hello, checked by this device. A relay that introduces itself again and again must not move a working route.
4. Linux: an incoming Tailscale connection also needs the interface that holds the own Tailscale address, if that can be learned reliably for an
   accepted TCP socket; otherwise `features.md` says that this relies on Tailscale's own firewall rules.
5. A hidden device asks with a throwaway key, so its lasting id is not shown. It lists others as before.
6. Port 7445 of an address is skipped only when 7445 itself is the listed route there.
7. The `tailscale` query can be cancelled and runs only on the search thread; the listening thread uses the last known address and at most wakes the
   search. Stopping takes under 1 s while the command hangs.
8. The KDE file carries a marker comment. A file without it is never overwritten or removed. Two hosts of one user: the second leaves the menu of the
   first alone (marker with the port), unless that host is gone.
9. The menu is written at most once a second for a first change and at most every 10 s while changes keep coming; no `fsync`.
10. Following one transfer does not count as looking at the list.
11. Tests for 1–3 and 5–10, each failing on the code before the fix. The reviewer's own tests may be used as a start.

**Caps** — files under 450 lines, Android under 350. **Verification** — L, A, `nearby-e2e.py --android`, ASan/UBSan and TSan on the nearby tests.

## Slice 5 — docs, site and version

`VERSION`, `linux/CMakeLists.txt` and `android/app/build.gradle.kts` to 1.8.0 with `versionCode` 11; `linux/CONTEXT.md`, `android/CONTEXT.md`,
`tests/CONTEXT.md`; `icm/_rules/11-stack-adapters.md` (hello, Tailscale rule); `icm/docs/features.md` (Nearby Devices: Tailscale, other people's
devices, relay speed, how phones find computers), `nearby-sharing-draft.md`, `roadmap-todos.md`, `history.md`; `site/index.html`: a `#next`
section with `data-after` set to the last release and the text `Nearby sharing over Tailscale.` / `Your devices also find each other and share files
over Tailscale, at home or away.`, and `Send from a right-click.` / `Dolphin, GNOME Files and Nemo list your devices under Send to GhostDesk.`

**Verification** — L, A, and:

```bash
node --experimental-default-type=module --test tests/*.test.mjs && python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py
```

Pass when `fail 0` and the command exits 0. **Do not touch** — site version and download links until release.
**Rollback** — `git checkout --` the listed files.

## Final gated step (approved by the owner on 2026-12-25)

- [ ] Independent security review of slices 1–3, with every serious finding fixed before anything is installed.
- [ ] Hand test between the Pixel 5 and this computer, as in the spec.
- [ ] Site, commit, push, tag `v1.8.0`, watch the workflows, update the desktop and the phone.

## Risks

- **More people can knock.** Everyone on the Tailscale network can reach the port, not only those on the Wi-Fi. The limits
  and the prompt are the same, and hiding closes the port for both.
- **Battery.** Asking phones wakes them for a moment, hence the slow pace.
- **Android and VPNs.** Some versions may treat incoming VPN connections differently; only Android 14 can be tested here.
- **Old versions.** 1.7 devices refuse Tailscale addresses, so both sides need 1.8.0.
