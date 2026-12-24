# Master plan — nearby sharing, step 1

- Run slug: `nearby-sharing-wifi`
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: auto-approved 2026-12-24 (auto-proceed)

## Goal

Discovery, encrypted transfer with accept or refuse, and background receiving on Linux and Android.

## Inputs read

- `linux/CONTEXT.md`, `android/CONTEXT.md`, `icm/_rules/01`, `02`, `03`, `05`, `07`, `08`, `11`
- `linux/src/mdns/tr_mdns.{c,h}`, `linux/src/transfer/tr_transfer.{c,h}`, `linux/src/tr_settings.{c,h}`,
  `linux/src/host/tr_host.c`, `tr_host_http.c`, `tr_host_internal.h`, `tr_host_transfer.c`,
  `linux/src/main.c`, `cli_commands.{c,h}`, `linux/include/tr_proc.h`, `linux/CMakeLists.txt`,
  `linux/src/panel/tr_panel_{internal,state,view}.h`, `tr_panel_{layout,render,events,state,actions}.c`
- `android/.../MainActivity.kt`, `AppNav.kt`, `data/{Models,SettingsRepository,FileTransferService,TransferStateStore}.kt`,
  `ui/hub/{HubScreen,HubViewModel}.kt`, `ui/settings/SettingsSheet.kt`, `AndroidManifest.xml`

## What has not been proven yet

Unlike the controller plan, no code here has been built. Two points carry the risk and are settled
first in their slice; if either fails, stop with `fail: deviation`:

- Android serving TLS with a key held in the Android Keystore (slice 6, checked on the Pixel 5).
- Two programs sharing UDP port 5353 with `avahi-daemon` and Chrome on this computer (slice 2).
  GhostDesk already answers there; receiving other devices' announcements is new.

## Contract (used by every slice)

**Identity.** (changed by slice 8b) An EC P-256 key with a self-signed certificate, kept for good. `id` is the first
32 lowercase hex digits of the SHA-256 of the key's DER SubjectPublicKeyInfo. Only the 91-byte uncompressed named-curve
P-256 form is accepted from a peer. The device code is the first 16 digits as `XXXX-XXXX-XXXX-XXXX`, uppercase.

**Announcement.** DNS-SD service `_ghostdesk-share._tcp`, instance name `GhostDesk <id>`, default port
7445. TXT entries: `v=1`, `id=<id>`, `name=<up to 63 bytes of UTF-8>`, `type=desktop` or `type=phone`.

**Connection.** TCP, then TLS 1.2 or newer. Both sides present their certificate; chains and host names
are not checked. The sender closes unless the receiver's `id` equals the announced one. The receiver
takes the sender's `id` from its certificate, never from the message.

**Frames.** 4-byte big-endian length, then that many bytes of UTF-8 JSON, 1 to 65536 bytes.

| Step | From | Frame |
|---|---|---|
| 1 | sender | `{"v":1,"type":"offer","name":string,"device":"desktop"\|"phone","files":[{"name":string,"size":integer}]}` |
| 2 | receiver | `{"type":"accept"}` or `{"type":"refuse","reason":R}` |
| 3 | sender | the raw bytes of every file, in order, exactly `size` each, with nothing between |
| 4 | receiver | `{"type":"done","saved":integer}` or `{"type":"error","reason":R}` |

`R` is one of `declined`, `timeout`, `busy`, `limit`, `space`, `hidden`, `invalid`, `size`, `storage`.
Unknown fields are ignored; an unknown reason is shown as "Refused". Cancelling closes the connection.
`v` other than 1 gets `refuse` with `invalid`.

**Limits.** 1–256 files; name 1–255 bytes; size 0 to 2^53-1 with a sum in the same range; TLS handshake
and offer 10 s each; answer 60 s (the sender waits 70 s); 30 s without a byte during a transfer; 8 open
connections; 3 waiting requests, 1 per sender `id`; free space must exceed the total by 64 MiB.

## Slice checklist

- [x] Slice 1 — Linux messages and identity
- [x] Slice 2 — Linux announce and browse
- [x] Slice 3 — Linux send and receive
- [x] Slice 4 — host routes, notifications, commands
- [x] Slice 5 — panel list, prompt, drop
- [x] Slice 6 — Android messages, identity, transfer
- [x] Slice 6b — resolution and refresh menus
- [x] Slice 7 — Android discovery and background service
- [x] Slice 8 — Android screens and Share menu
- [x] Slice 8b — fix the security findings
- [x] Slice 8c — fix the second review
- [x] Slice 9 — docs, site and version (also slice 6b)

Shared Linux verification, named **L** below:

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'
```

```bash
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless
```

L passes when both exit 0 and CTest prints `100% tests passed`. Shared Android verification, **A**:

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug)
```

A passes on `BUILD SUCCESSFUL`. L and A do not depend on each other. `version.test.mjs` fails until slice 9.

## Slice 1 — Linux messages and identity

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `linux/src/nearby/tr_nearby_wire.h`, `.c` | create | `tr_nearby_offer_t`, `tr_nearby_offer_parse`, `tr_nearby_offer_build`, `tr_nearby_reply_parse`, `tr_nearby_reply_build` |
| `linux/src/nearby/tr_nearby_identity.h`, `.c` | create | `tr_nearby_identity_t`, `tr_nearby_identity_load`, `tr_nearby_identity_free`, `tr_nearby_id_from_cert`, `tr_nearby_code` |
| `tests/fixtures/nearby-offer.json` | create | shared example request |
| `linux/tests/test_nearby_wire.c` | create | `main` |
| `linux/CMakeLists.txt` | edit | `TR_LINUX_SOURCES`, `OpenSSL::SSL`, target `test_nearby_wire` |

**Edit instructions**

1. `tr_nearby_wire.h`: `typedef struct { char name[256]; uint64_t size; } tr_nearby_file_t;` and
   `typedef struct { char name[64]; char device[8]; tr_nearby_file_t *files; size_t count; uint64_t total; } tr_nearby_offer_t;`.
   `bool tr_nearby_offer_parse(const char *json, size_t len, tr_nearby_offer_t *out)` uses
   `tr_json_parse` and returns false for every breach of the limits, a missing field, a fractional or
   negative size, or `v` other than 1. `tr_nearby_offer_free` frees `files`. A `device` other than
   `phone` becomes `desktop`. Control characters in names are replaced by `_`.
2. `tr_nearby_offer_build` and `tr_nearby_reply_build(const char *type, const char *reason, int64_t saved)`
   return malloc'd JSON made with `tr_jb_*`. `tr_nearby_reply_parse` fills `type[16]`, `reason[16]`, `saved`.
3. `tr_nearby_identity_load(const char *path, tr_nearby_identity_t *out)`: read a PEM file holding the
   key and certificate. If it does not exist, create a P-256 key and a certificate with subject
   `CN=GhostDesk`, serial from `RAND_bytes`, valid from now minus one day for 100 years, signed with
   SHA-256, and store it through `tr_settings_write_atomic_0600`. If the file exists but cannot be
   read or parsed, return false; never replace it silently. The struct holds `EVP_PKEY *key; X509 *cert; char id[17];`.
4. Fixture: name `Zoé's phone`, device `phone`, files `photo 1.jpg` (5 bytes) and `vide.txt` (0 bytes).
5. Test: the fixture parses to those values and total 5; each limit fails just beyond its edge; build
   then parse returns the same offer; `../x` stays unchanged here, because slice 3 cleans names; a new
   identity loads twice with the same `id`; file mode is 0600; a damaged file returns false.
6. CMake: add the two `.c` files to `TR_LINUX_SOURCES`, link `OpenSSL::SSL` beside `OpenSSL::Crypto` on
   the main target, and add the test with `src/tr_json.c`, `src/tr_settings.c`, both nearby files,
   `OpenSSL::SSL OpenSSL::Crypto pthread`, and definition `FIXTURES="${CMAKE_CURRENT_SOURCE_DIR}/../tests/fixtures"`.

**Do not touch** — `tr_settings.c`, `tr_json.c`, any existing route.

**Verification** — L.

**Line cap and boundaries** — each new file under 300 lines. `src/nearby/` may use `tr_json`,
`tr_settings`, `tr_proc`, `mdns/` and `transfer/`; never `host/` or `panel/`.

**Context Sync and rollback** — slice 9. Rollback: delete the new files, `git checkout -- linux/CMakeLists.txt`.

## Slice 2 — Linux announce and browse

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `linux/src/mdns/tr_mdns.h`, `.c` | edit | `tr_mdns_config_t`, `prepare_names`, `w_rr_txt`, `tr_mdns_build_announce`, `tr_mdns_handle_query`, `tr_mdns_matches`, `dns_read_name` |
| `linux/src/mdns/tr_mdns_browse.h`, `.c` | create | `tr_mdns_found_t`, `tr_mdns_parse_response`, `tr_mdns_browse_start`, `tr_mdns_browse_stop` |
| `linux/tests/test_mdns.c` | edit | new cases |
| `linux/tests/test_mdns_browse.c` | create | `main` |
| `linux/CMakeLists.txt` | edit | sources and tests |

**Edit instructions**

1. Add to `tr_mdns_config_t`: `char service[64]; char instance[64]; char txt[4][96]; size_t txt_count;`.
   Empty `service` means `_ghostdesk._tcp.local`; empty `instance` means today's name. `mdns_names_t` gains
   `char service[64]`, set in `prepare_names` and used wherever `TR_MDNS_SVC_TYPE` is written or
   compared. When `txt_count > 0`, `w_rr_txt` writes exactly those strings. `tr_mdns_matches`
   compares the new fields. With empty new fields every produced packet stays byte-identical.
2. Rename `dns_read_name` to `tr_mdns_read_name`, make it non-static and declare it in `tr_mdns.h`.
3. `tr_mdns_found_t { char id[17]; char name[64]; char type[8]; char ip[46]; uint16_t port; bool gone; }`.
   `size_t tr_mdns_parse_response(const uint8_t *pkt, size_t len, const char *service, const char *src_ip, tr_mdns_found_t *out, size_t cap)`:
   ignore packets without the response bit; walk answers, authority and additional records; join SRV and
   TXT by owner name; take `ip` from an A record matching the SRV target, else `src_ip`. Skip an entry
   whose `v` is not `1`, whose `id` is not 16 hex digits, or whose port is 0. `gone` is true when a PTR
   or SRV has TTL 0. Every read is bounds-checked; a bad packet returns 0.
4. `tr_mdns_browse_start(const char *service, const char *if_ip, void (*on_found)(void *, const tr_mdns_found_t *), void *user)`:
   a thread with its own socket, opened exactly as in `tr_mdns_start`, sends a PTR query without
   the unicast bit at 0, 1 and 3 s, then every 20 s, and calls `on_found` for each result.
5. Tests: default config bytes unchanged against a copy captured before the edit; a share announcement
   parses back to the same fields; goodbye sets `gone`; truncating a valid packet at every length and
   10,000 random packets never crash; in the isolated namespace, announce and browse find each other.

**Do not touch** — `tr_host_sync_direct_mdns`, `windows/`.

**Verification** — L, then the isolated run:

```bash
unshare -rn sh -c 'ip link set lo up; ip link set lo multicast on; ip route add 224.0.0.0/4 dev lo; ctest --test-dir linux/build-full -R "^test_mdns" --output-on-failure'
```

Pass when both `test_mdns` and `test_mdns_browse` pass. The namespace part of `test_mdns_browse` skips
itself when `GD_MDNS_NET` is unset, so the normal run stays independent of the network; set
`GD_MDNS_NET=1` inside the `unshare` command.

**Line cap and boundaries** — `tr_mdns.c` stays under its declared exception, `tr_mdns_browse.c` under 350.

**Context Sync and rollback** — slice 9. Rollback: `git checkout -- linux/src/mdns linux/tests/test_mdns.c linux/CMakeLists.txt` and delete the new files.

## Slice 3 — Linux send and receive

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `linux/src/nearby/tr_nearby.h` | create | `tr_nearby_t`, `tr_nearby_config_t`, `tr_nearby_transfer_t`, functions below |
| `linux/src/nearby/tr_nearby.c` | create | life cycle, device list, transfer list |
| `linux/src/nearby/tr_nearby_receive.c` | create | listener, prompt wait, saving |
| `linux/src/nearby/tr_nearby_send.c` | create | outgoing transfer |
| `linux/src/nearby/tr_nearby_tls.h`, `.c` | create | contexts, timed read and write, frames |
| `linux/src/nearby/tr_nearby_guard.h`, `.c` | create | `tr_nearby_ip_allowed`, `tr_nearby_guard_*` |
| `linux/tests/test_nearby.c` | create | `main` |
| `linux/CMakeLists.txt` | edit | sources and test |

**Edit instructions**

1. `tr_nearby.h`: `tr_nearby_start(const tr_nearby_config_t *)`, `tr_nearby_stop`, `tr_nearby_set_visible`,
   `tr_nearby_devices(copy out)`, `tr_nearby_transfers(copy out)`,
   `tr_nearby_send(n, id, paths, count, out_transfer_id, err, cap)`, `tr_nearby_answer(n, transfer_id, accept)`,
   `tr_nearby_cancel(n, transfer_id)`. Config: identity path, display name, port, `tr_transfer_t *`,
   `answer_timeout_ms`, `bool discovery`, and `void (*on_change)(void *user, const tr_nearby_transfer_t *)`.
   A transfer holds a random 16-hex `id`, direction, peer name, id and type, first file name, `count`,
   `total`, `done`, `state` (`waiting`, `active`, `done`, `refused`, `failed`, `cancelled`), `reason`.
   Keep the 16 newest transfers; an unfinished one is never dropped.
2. TLS: `SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT` with a callback that accepts any
   certificate, minimum TLS 1.2, session cache and tickets off. Sockets are non-blocking; every wait is
   a `poll` that also watches the transfer's stop pipe, so cancel and shutdown act at once.
3. `tr_nearby_ip_allowed`: 10/8, 172.16/12, 192.168/16, 169.254/16, 100.64/10 and 127/8 only. Others are
   closed before TLS. The guard keeps 64 addresses and applies the "three in ten minutes" rule with a
   monotonic clock passed in as an argument, so tests control time.
4. Receive: check visibility, guard, limits, waiting requests and `statvfs` of the Downloads folder in that
   order, replying with the matching reason. Wait for `tr_nearby_answer`. For each file call
   `tr_transfer_begin_upload(t, name, "downloads", NULL, NULL, NULL, false, …)`, write exactly `size` bytes,
   then `tr_transfer_finish_upload`. That function percent-decodes names, so replace every `%` by `%25`
   first. On any failure `tr_transfer_abort_upload`. Bytes after the last
   file, or a close before it, give `size`. Existing name cleaning and numbering apply.
5. Send: open every path with `O_NOFOLLOW` and require a regular file before connecting, else
   `"<name> is not a file that can be sent."`. Connect within 5 s, compare `id`, send the offer, wait, then
   stream in 256 KiB pieces. A file that shrinks fails with `size`; extra bytes of a growing one are not sent.
   Device list: an unseen device is kept for 60 s, then removed unless a TCP connection to it opens
   within 1 s, so a sleeping phone that answers stays listed.
6. Test with two instances on 127.0.0.1, `discovery` false and devices added by a test-only function
   `tr_nearby_test_add_device` compiled under `TR_NEARBY_TEST_HOOKS`: every case in the spec's first
   acceptance line, 0-byte and 20 MiB files compared by SHA-256, answer timeout set to 300 ms, and no
   `.ghostdesk.part.*` file left after any failure.

**Do not touch** — `linux/src/transfer/`, `linux/src/tailhttp/`, `linux/src/host/`.

**Verification** — L, then the same test under sanitizers:

```bash
cmake -S linux -B linux/build-asan -G Ninja -DCMAKE_BUILD_TYPE=Debug -DGHOSTDESK_ENABLE_HUB_UI=OFF -DCMAKE_C_FLAGS="-fsanitize=address,undefined" && cmake --build linux/build-asan --target test_nearby test_nearby_wire test_mdns_browse && ctest --test-dir linux/build-asan -R 'nearby|browse' --output-on-failure
```

Pass when all listed tests pass with no sanitizer report. `linux/build-asan` is build output, so
confirm that `git status` does not list it.

**Line cap and boundaries** — each file under 450 lines. No lock is held during network or disk work or
while calling `on_change`.

**Context Sync and rollback** — slice 9. Rollback: delete the new files, `git checkout -- linux/CMakeLists.txt`.

## Slice 4 — host routes, notifications, commands

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `linux/src/host/tr_host_nearby.c` | create | `tr_host_nearby_start`, `tr_host_nearby_stop`, `tr_host_handle_nearby` |
| `linux/src/nearby/tr_nearby_notify.h`, `.c` | create | `tr_nearby_notify_start`, `_stop`, `_change`, `tr_nearby_escape` |
| `linux/src/host/tr_host_internal.h`, `tr_host.c`, `tr_host_http.c` | edit | field `nearby`; `tr_host_start`, `tr_host_stop`; route before `/api/control-state` |
| `linux/src/cli_nearby.c`, `linux/src/cli_commands.h`, `linux/src/main.c` | create, edit | `gd_cmd_nearby`, `gd_cmd_send`, `print_help`, `main` |
| `linux/tests/test_nearby.c`, `linux/CMakeLists.txt` | edit | escape and state cases; sources |

**Edit instructions**

1. Every path that starts with `/api/nearby` answers 403 `Local access required.` unless
   `local && !is_direct_req`, the same condition as `/api/direct`. The existing Origin check still applies.
   - `GET /api/nearby` → `{"visible":bool,"name","code","devices":[{"id","name","type","code"}],"transfers":[{"id","incoming":bool,"name","peerId","type","code","file","count","total","done","state","reason"}]}`
   - `POST /api/nearby/send` `{"id","files":[absolute paths]}` → `{"transfer"}`
   - `POST /api/nearby/answer` `{"transfer","accept":bool}`, `/cancel` `{"transfer"}`, `/visible` `{"visible":bool}` → `{}`
   - Errors: 400 with the message from slice 3, 404 `That device is no longer nearby.` or `That transfer has ended.`
2. Visibility is stored as `{"visible":bool}` in `~/.config/ghostdesk/nearby.json` through
   `tr_settings_write_atomic_0600`; missing or damaged means visible. The identity is `nearby-key.pem` beside it.
   A failed start logs `[nearby] unavailable: <why>` and the host runs on without it.
3. Notifications run on one worker thread fed by a queue of changes. A waiting request runs, through
   `tr_proc_capture_cancellable`: `notify-send -a GhostDesk -t 60000 -A accept=Accept -A refuse=Refuse -- "<name> wants to send <n> files" "<first file> and <n-1> more · <size> · Code <code>"`.
   Output `accept` or `refuse` calls `tr_nearby_answer`; anything else leaves the request waiting.
   If the request is answered elsewhere, the stop flag ends the command.
   Progress uses `-p` once, then `-r <id> -h int:value:<percent>` at most once a second. The final notice of an
   incoming transfer has `-A open=Open folder`, which runs `xdg-open` on the Downloads folder.
   Each prompt runs on its own short-lived thread, so one waiting prompt never delays another.
4. `tr_nearby_escape` turns `&`, `<` and `>` into entities for every piece of text from another device.
5. Commands: `ghostdesk nearby [--json]` lists devices and waiting requests;
   `ghostdesk nearby accept|refuse <transfer>`, `ghostdesk nearby on|off`; `ghostdesk send --to <name or code> <file>…`
   resolves paths with `realpath`, shows progress and exits 0 only when the transfer is done. A name that
   matches two devices exits 1 and prints both codes. `--help` prints help and does nothing else.

**Do not touch** — authentication code, `/api/files/*`, `tr_omarchy_notify`.

**Verification** — L, then a full run between two hosts:

```bash
python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli
```

This slice also creates `.blocks/nearby-e2e.py`, with its line in `.blocks/INDEX.md`: it starts two hosts with
separate `HOME`, `XDG_CONFIG_HOME` and `XDG_DOWNLOAD_DIR` inside one `unshare -rn` namespace prepared as in
slice 2, waits for discovery, sends a file through the command line, accepts it, compares SHA-256, checks that
`/api/nearby` through the Direct listener answers 401 or 403, and prints one JSON object. Pass when
it prints `"ok": true` within 60 s.

**Line cap and boundaries** — new files under 350 lines. `tr_host_http.c` gains fewer than 10 lines.

**Context Sync and rollback** — slice 9. Rollback: delete the new files, `git checkout -- linux .blocks`.

## Slice 5 — panel list, prompt, drop

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `linux/src/panel/tr_panel_nearby.h`, `.c` | create | `tr_panel_nearby_parse`, `tr_panel_nearby_draw_row`, `tr_panel_nearby_click`, `tr_panel_nearby_send` |
| `linux/src/panel/tr_panel_drop.h`, `.c` | create | `tr_panel_drop_attach`, `tr_panel_drop_detach`, `tr_panel_uri_list_parse` |
| `linux/src/panel/tr_panel_state.h`, `tr_panel_state.c` | edit | `nearby[24]`, `nearby_count`; refresh, merge, preview |
| `linux/src/panel/tr_panel_view.h`, `tr_panel_layout.c`, `tr_panel_render.c` | edit | hits `TR_HIT_NEARBY_ROW`, `_ACCEPT`, `_REFUSE`, `_CANCEL`; row count; drawing |
| `linux/src/panel/tr_panel_internal.h`, `tr_panel_events.c`, `tr_panel_wayland.c`, `tr_panel_actions.c` | edit | `ddm`, `data_device`, `drop_row`; registry, teardown, click dispatch |
| `linux/tests/test_panel_nearby.c`, `linux/CMakeLists.txt` | create, edit | `main`; sources |

**Edit instructions**

1. A nearby row is `{ kind (request, transfer, device), id, transfer, name, detail, percent }`. Rows are listed
   after sessions and before Tailscale computers, requests first. `tr_panel_refresh_live_state` fills them from
   `GET /api/nearby` with `tr_panel_local_http_request`; the refresh interval drops to 1 s while a request
   or transfer is open. All row counts in layout, scrolling and hit testing add `nearby_count`.
2. Request row: name, "`<file>` and N more · size · code", buttons `Refuse` and `Accept`. Transfer row: a thin
   progress bar in `pal->accent` and `Cancel`. Device row: name, code, and `Drop files here`; no button.
   With no device: `No devices found on this network` and `Guest Wi-Fi often hides devices from each other.`
3. `tr_panel_drop_attach` binds `wl_data_device_manager` version 3 or lower and creates the data device once the
   seat exists. On enter and motion it hit-tests: over a device row it accepts `text/uri-list` with the
   copy action and sets `drop_row`, drawn with `pal->hover` and an accent border; elsewhere it accepts NULL.
4. On drop it receives into a pipe read by a detached worker with a 5 s limit and 1 MiB cap, finishes the
   offer, and posts `/api/nearby/send`. `tr_panel_uri_list_parse` keeps `file://` and
   `file://localhost` URIs, percent-decodes them, skips comment lines, and refuses NUL bytes and more than
   256 entries. A folder shows the toast `Folders can't be sent yet`.
5. Wayland objects are released on leave, on a new offer and on exit. The fuzz mode never binds the data device.
6. Test: URI parsing, including `%20`, UTF-8, CRLF, remote hosts and bad escapes; JSON to rows; ordering.
   Add three nearby rows, one of each kind, to `tr_panel_populate_preview_state`.

**Do not touch** — `tr_wayland_dnd*.c`, which act as a drag source for the viewer.

**Verification** — L, then a picture of the panel to inspect:

```bash
linux/build-full/ghostdesk panel --render-preview /tmp/panel-nearby.png
```

Pass when the PNG shows the three row kinds without cut-off text or overlap. Dropping from Dolphin
is part of the hand test.

**Line cap and boundaries** — new files under 350 lines. `tr_panel_*.c` files over 500 lines keep
their exception and gain only calls into the new files. Nothing here is built into `ghostdesk-cli`.

**Context Sync and rollback** — slice 9. Rollback: delete the new files, `git checkout -- linux/src/panel linux/CMakeLists.txt`.

## Slice 6 — Android messages, identity, transfer

**Files and symbols** (package folder `android/app/src/main/java/com/ghostdesk/android/nearby/`)

| Path | Action | Symbols |
|---|---|---|
| `NearbyWire.kt` | create | `NearbyFile`, `NearbyOffer`, `NearbyReply`, `readFrame`, `writeFrame` |
| `NearbyIdentity.kt` | create | `NearbyIdentity`, `nearbyId`, `nearbyCode`, `nearbySslContext` |
| `NearbyTransfer.kt` | create | `sendFiles`, `receiveFiles`, `NearbyGuard`, `isLocalAddress` |
| `android/app/src/test/java/com/ghostdesk/android/NearbyTest.kt` | create | JVM tests |
| `android/app/src/androidTest/java/com/ghostdesk/android/NearbyIdentityTest.kt` | create | device test |
| `android/app/build.gradle.kts`, `android/gradle/libs.versions.toml` | edit | test runner, `androidx.test` runner and junit, fixture folder as a test resource |

**Edit instructions**

1. Do instruction 5 first with the identity alone. If the device test fails, stop.
2. Wire types use `kotlinx.serialization` with `ignoreUnknownKeys`; parsing applies the contract's limits and
   throws `NearbyException(reason)`.
3. Identity: `KeyPairGenerator` on `AndroidKeyStore`, alias `ghostdesk-nearby`, `secp256r1`, purposes sign and verify,
   digests `NONE`, `SHA256`, `SHA384`, `SHA512`, certificate valid for 100 years. The trust manager accepts any
   certificate and is used only by `nearbySslContext`; callers must then compare ids. State that in its comment.
4. `sendFiles` and `receiveFiles` take streams, a clock and callbacks, not Android classes, and follow the contract
   step by step. Cancelling closes the socket. The guard has the same rules as slice 3.
5. Device test: create the identity, open a server and a client `SSLSocket` on 127.0.0.1 with client
   certificates required, exchange one frame, and check both ids. Loading the identity again gives the same id.
6. JVM tests with a key made by `KeyPairGenerator` and a stored test certificate: the shared fixture, every limit,
   and send to receive with accept, refuse, wrong size and cancel.

**Do not touch** — `HostApiClient.kt`, `FileTransferService.kt`, the signing setup.

**Verification** — A, then with the Pixel 5 connected through adb:

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:connectedDebugAndroidTest)
```

Pass on `BUILD SUCCESSFUL`. This task can uninstall the app when it ends, which would erase the saved
computers. So first give build type `debug` `applicationIdSuffix = ".debug"` in `build.gradle.kts`, which
makes it a separate app, and confirm that `adb shell pm list packages com.ghostdesk.android` shows the
normal app before and after. The FileProvider authority already follows `${applicationId}`.

**Line cap and boundaries** — each file under 350 lines; no Compose or Context in `NearbyWire.kt` and `NearbyTransfer.kt`.

**Context Sync and rollback** — slice 9. Rollback: delete the new files, `git checkout -- android`.

## Slice 6b — resolution and refresh menus

Added on the owner's request. It shares nothing with nearby sharing except the release.

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `web/quality.js` | edit | `RESOLUTIONS`, `REFRESH_RATES`, `isQuality`, `makeQuality`, `splitQuality`, `migrateQuality`, `qualityParams`, `qualityMaxSize`, `hostPacing`, `qualityLabel` |
| `web/quality-menus.js` | create | `renderQualityMenus`, used by both screens |
| `web/panel-stream.js`, `web/session-controls.js` | edit | quality groups replaced by `renderQualityMenus` |
| `web/panels.js`, `web/session.js`, `web/app.js`, `web/dock-menu.js` | edit | `setQuality`, offer request, `viewerHzReady`, menu label |
| `web/index.html`, `web/controls.css` | edit | `modulepreload`; menu rows if the existing `.ccRow` select styling is not enough |
| `web/i18n.js`, `web/i18n/*.json` | edit | strings below |
| `linux/src/host/tr_host_offer.c`, `linux/src/host/tr_host_sessions.c` | edit | optional boolean `steady` |
| `tests/quality.test.mjs`, `tests/control-center.test.mjs`, `linux/tests/test_host_media_wire.c` | edit | cases below |
| `.blocks/live-fps.py` | edit | new ids, default `720p-30,720p-60,1080p-60,saver` |

**Edit instructions**

1. A quality stays one saved string, `saver` or `<resolution>-<refresh>`, with resolution `360p`, `480p`, `720p`, `1080p`,
   `native` and refresh `30`, `60`, `auto`. Boxes, long by short side: 640×360, 854×480, 1280×720, 1920×1080. Limits in
   Mbps at 30 and 60 fps: 1.5/2.5, 2.5/4, 4/7, 8/14; Auto uses the 60 fps value, times 1.4 above 60; native has none.
   `saver` keeps 1280×720, 30 fps, 2.5 Mbps. Fps for `auto` is null, as native is today.
2. Migration, also for old per-display and legacy values: `native` → `native-auto`, `game_720p60` → `720p-60`,
   `game_720p30` → `720p-30`, `saver` stays; anything unknown → `native-auto`. `ghostdesk.quality.last` keeps the last
   choice other than `saver`, so turning Data Saver off returns to it (default `720p-30`).
3. `hostPacing(id)` → `{preset, steady}`: `saver` gives `{preset:'saver', steady:false}`; every other id gives
   `{preset:'native', steady: refresh !== 'auto'}`. The offer and both live updates in `setQuality` send both fields.
   `fastStart` is true except for `native-auto`. If 60 is chosen and the display or viewer supports less, the
   highest supported rate is used, as today.
4. Host: read `steady` only when it is a boolean, after the preset, and let it override
   `gd_preset_is_steady(preset)` for `s->steady_fps` and `tr_capture_set_steady`, in the offer and in `/stream`, even
   without a preset there. Without the field, behaviour is unchanged. `tr_host_sessions.c` also accepts it alone.
5. `renderQualityMenus({value, onChange})` returns `{nodes, sync(id)}`: two labelled native `<select>`s and a Data Saver
   `switchRow`. Data Saver on disables both menus and shows its fixed values. The description line under them
   shows size, rate and limit, or `cc.nativeDesc`. Every control is at least 44 px high on touch screens.
6. Strings, translated in all eight packs: `cc.resolution` "Resolution", `cc.refresh` "Refresh rate", `quality.auto`
   "Auto (max)", `quality.fps` "{n} fps" (follow each pack's existing fps style). Remove `quality.game_720p60` and
   `quality.game_720p30`. `qualityLabel` gives for example `720p · 60 fps`, `Native · Auto (max)`, `Data Saver`.
7. Tests: every id's parameters, migration of every old value, round trip of make and split, portrait and small displays,
   `hostPacing`, that both live updates and the offer send `steady`, and host cases for `steady` true, false, absent,
   wrong type and overriding a preset.

**Do not touch** — `linux/src/session/tr_game_presets.c` (old viewers still send its names), `linux/src/capture/`,
`windows/`, `android/`, `linux/src/nearby/`.

**Verification** — L, then at the same time:

```bash
node --experimental-default-type=module --test $(ls tests/*.test.mjs | grep -v version.test)
```

```bash
python3 tests/web_smoke.py
```

```bash
python3 .blocks/web-shots.py --out /tmp/quality-shots --sizes 320x640,412x915,844x390,1280x800 --states connection,control
```

Then, alone, because it measures speed:

```bash
python3 .blocks/live-fps.py --bin linux/build-full/ghostdesk --seconds 5 --qualities 360p-30,720p-60,1080p-60,saver
```

Pass when `fail 0`, smoke passes, no overflow or small target is reported, and the measured rates for `-30` and `-60`
are within 1 fps on both the still and the moving screen, at the chosen size.

**Line cap and boundaries** — `web/panels.js` keeps its exception and does not grow by more than 5 lines.
`quality-menus.js` may import `quality.js`, `i18n.js` and `session-controls.js` helpers without creating an import cycle.

**Context Sync and rollback** — slice 9, which also updates the Quality Setting feature, the stream presets row in
`icm/_rules/11-stack-adapters.md`, `web/CONTEXT.md` and the site. Rollback: `git checkout --` the listed files.

## Slice 7 — Android discovery and background service

**Files and symbols** (same package folder)

| Path | Action | Symbols |
|---|---|---|
| `NearbyDiscovery.kt` | create | `NearbyDevice`, `NearbyDiscovery` |
| `NearbyStorage.kt` | create | `NearbyStorage.create`, `finish`, `abort`, `freeBytes` |
| `NearbyHub.kt` | create | `NearbyHub` with `devices`, `transfers`, `visible` as `StateFlow` |
| `NearbyService.kt` | create | `NearbyService`, `NearbyBootReceiver` |
| `NearbyNotifications.kt` | create | channels and builders |
| `android/app/src/main/AndroidManifest.xml` | edit | permissions, service, receiver |
| `data/Models.kt` | edit | `AppSettings.receiveInBackground: Boolean = false`, `nearbyVisible: Boolean = true` |

**Edit instructions**

1. Discovery uses `NsdManager` to register and discover `_ghostdesk-share._tcp`. On API 34 and newer resolve with
   `registerServiceInfoCallback`, below that with `resolveService`, one at a time through a queue. Drop the phone's
   own `id` and entries that break the contract. Hold a `WifiManager.MulticastLock` only while the app is open.
2. `NearbyHub` is one object per process that owns the listener, discovery and transfers. It runs while
   `MainActivity` is started or `NearbyService` runs, and stops when neither does.
3. Storage: API 29 and newer use `MediaStore.Downloads` with `IS_PENDING`, below that the app's external Download
   folder. Names are cut to their last path part, control characters and `\ / : * ? " < > |` become `_`, and an empty
   name or one of dots becomes `file`. An aborted entry is deleted.
4. Service type `connectedDevice` with permissions `FOREGROUND_SERVICE_CONNECTED_DEVICE`, `CHANGE_WIFI_MULTICAST_STATE`,
   `ACCESS_WIFI_STATE` and `RECEIVE_BOOT_COMPLETED`. Its notification is low importance: `Ready to receive files`, action
   `Turn off`. The boot receiver is not exported beyond the system broadcast and starts the service only if the
   setting is on. A refused start turns the setting off and logs the reason.
5. A request posts a high-importance notification with `Accept` and `Refuse`, sent to the service or hub through
   explicit immutable `PendingIntent`s that carry only the transfer id. It is removed when answered or after 60 s.
   Progress updates at most twice a second and offers `Cancel`; the result opens Downloads.
6. JVM tests: name cleaning, announcement filtering, and the hub's start and stop conditions.

**Do not touch** — `FileTransferService.kt` and its `dataSync` type.

**Verification** — A. Pass on `BUILD SUCCESSFUL`.

**Line cap and boundaries** — each file under 350 lines. The hub knows nothing about Compose.

**Context Sync and rollback** — slice 9. Rollback: delete the new files, `git checkout -- android`.

## Slice 8 — Android screens and Share menu

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `ui/nearby/NearbySection.kt` | create | `NearbySection`, `NearbyRequestDialog`, `NearbyTransferCard` |
| `ui/share/ShareTargetDialog.kt` | create | `ShareTargetDialog`, moved out of `MainActivity.kt` |
| `MainActivity.kt` | edit | `onStart`, `onStop`, share handling |
| `AppNav.kt`, `ui/hub/HubScreen.kt`, `ui/hub/HubViewModel.kt` | edit | nearby state and actions |
| `ui/settings/SettingsSheet.kt` | edit | two `SettingSwitchRow`s |

**Edit instructions**

1. `NearbySection` sits under the saved computers, and also in the empty Hub, titled `NEARBY`. A row shows icon,
   name and code; tapping it opens the file picker and sends. Empty text as in slice 5.
2. A device whose address equals a saved computer's host is shown only as the saved computer.
3. The share dialog lists saved computers, then nearby devices. Sharing with one saved computer no
   longer sends at once when nearby devices are listed. With no saved computer the dialog opens and
   waits for nearby devices instead of failing. Shared text offers saved computers only.
4. `NearbyRequestDialog` appears over the Hub while the app is open: sender, code, up to five file names,
   `and N more`, total size, `Refuse`, `Accept`. Back or a tap outside does nothing, so it is never answered by accident.
5. Settings: `Receive in the background` / `Shows a small permanent notification`; `Visible nearby` / `Let devices
   on this network find this phone`. The first asks for the notification permission and stays off if it is refused.
6. Every control has a text or `contentDescription` and a height of at least 48 dp.

**Do not touch** — the viewer, `QrScannerScreen.kt`, `AddEditMachineDialog.kt`.

**Verification** — A, then `:app:assembleRelease` to prove that minification keeps the new code:

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleRelease)
```

Pass on `BUILD SUCCESSFUL`.

**Line cap and boundaries** — new files under 350 lines; `HubScreen.kt` under 500, `MainActivity.kt` gets shorter.

**Context Sync and rollback** — slice 9. Rollback: delete the new files, `git checkout -- android`.

## Slice 8b — fix the security findings

An independent review on 2026-12-24 tested slices 1–7. Every finding below gets a fix and a test that fails without it.

**Files and symbols** — `linux/src/nearby/*`, `linux/src/mdns/tr_mdns_browse.{c,h}`, `linux/src/panel/tr_panel_nearby*.c`,
`linux/src/cli_nearby.c`, `linux/src/host/tr_host_nearby.c`, `android/app/src/main/java/com/ghostdesk/android/nearby/*`,
`android/.../ui/nearby/NearbySection.kt` (only if a code or name is formatted there), their tests, `.blocks/nearby-e2e.py`.

**Edit instructions**

1. **Crash by nested JSON (Android, blocking).** `NearbyWire.decode` rejects nesting deeper than 8, counted outside strings,
   before parsing, with reason `invalid`. The receive thread also turns any `Throwable` from one connection into a closed
   connection. Test: 65,000 `[` as a size, and as an unknown field.
2. **Endless TLS records (Linux, blocking).** Clear `SSL_MODE_AUTO_RETRY` on every context, check deadline and stop between
   reads, and close after 100 reads in a row that yield no data. Test: a client that floods KeyUpdate after its
   offer; answer timeout, cancel and stop each act within 1 s.
3. **Forgeable device codes (blocking).** Apply the new Identity contract on both sides: hash the public key, refuse any
   other key type, curve or encoding with `identity`, 32-digit ids everywhere including buffers, TXT and routes. Existing key
   files keep working. Tests: changed signature or certificate fields give the same id; RSA, P-384 and compressed
   or explicit-parameter P-256 keys are refused; both languages give one id for one stored test certificate.
4. **Slow sender (Android).** A watchdog closes the link at the handshake, offer, answer and idle deadlines and on cancel or
   stop; the ticket holds the receiving socket too. The idle limit counts whole progress: under 1 KiB in 30 s is idle.
   Same rule on Linux. Test: one byte per 90 ms, cancelled at 0.1 s, ends within 1 s.
5. **Faked code in the prompt.** Everywhere a request is shown (notification, panel, command line, Android) the code and
   size come first, then the names. One function per language prepares a name for display: remove control, bidi, zero-width,
   U+2028 and U+2029 characters, and shorten the middle to at most 60 characters, keeping the extension. Test
   with the reviewer's name: `photo.jpg · 2.1 MB · Code 3F2A-91BC-44D0`, three U+2028 and U+202E.
6. **Announced addresses.** Linux uses only the packet's source address. Android refuses an announced address outside the
   ranges of instruction 7.
7. **Who may connect.** Accept only peers inside a subnet of one of this device's own Wi-Fi or Ethernet interfaces, plus
   loopback. On Linux read them with `getifaddrs` per connection and skip interfaces that are down or have a /32 mask;
   on Android use the `LinkProperties` of networks with Wi-Fi or Ethernet transport. 100.64/10 is no longer accepted: Tailscale
   is a later step. Tests inject the interface list.
8. **Fair limits.** At most 3 connections, 1 waiting request and 8 listed devices per address, inside the totals.
9. **Locked phone.** Below API 31 the notification's Accept opens the app instead of accepting.
10. Update the Safety section of the spec where 7 and 8 change it.

**Do not touch** — saving, `tr_transfer`, the host's authentication, anything outside nearby sharing.

**Verification** — L and A; `nearby-e2e.py` with and without `--android`; the nearby and browse tests under ASan/UBSan and
TSan; with the phone on adb, `connectedDebugAndroidTest` for the debug app only. Pass when all pass.

**Line cap and boundaries** — files stay under 450 lines; split by topic when needed.

**Context Sync and rollback** — slice 9.

## Slice 8c — fix the second review

A second independent review found ten points. Runs after slice 9 and updates the same docs where behaviour changes.

**Files and symbols** — `linux/src/nearby/*`, `linux/src/panel/tr_panel_nearby*.c`, `linux/src/cli_nearby.c`,
`android/app/src/main/java/com/ghostdesk/android/{nearby,ui/nearby,ui/share}/*`, `MainActivity.kt`,
`data/FileTransferService.kt`, their tests, `icm/docs/features.md`, `android/CONTEXT.md`.

**Edit instructions**

1. **A device name can fake a code (blocking).** Every prompt has a fixed heading, `A nearby device wants to send N file(s)`,
   then `Code XXXX-…` with that word everywhere including the panel, then the size, then the name in quotes, then files.
   The same function that prepares names replaces, in device and file names, every run that looks like a device code: two or
   more groups of four hex digits joined by any dash or space-like character, or 12 or more hex digits in a row, by `…`,
   after mapping full-width forms to ASCII. If the panel's row is too small for both, the code wins and the name is shortened. Lists
   of devices (not prompts) keep name then code.
2. **Shared `file:` and own-provider links.** One intake check for every share, before any target: only `content:` links, not
   from this app's own provider. Nothing is sent without a tap, also with a single saved computer: the dialog always opens,
   so the 2 s wait goes away. This covers shared text too.
3. **Covered dialogs.** Request and share dialogs set `filterTouchesWhenObscured`, and Accept and the send targets also ignore
   touches flagged as partly obscured. On API 31 and newer the dialog window hides overlays (`setHideOverlayWindows`, with the
   normal permission `HIDE_OVERLAY_WINDOWS`).
4. **Display cleaning.** Also remove U+FE00–FE0F, U+17B4–17B5, U+FFF0–FFF8, U+1BCA0–1BCA3, U+E0000–E0FFF, and keep at most two
   combining marks in a row.
5. **Forged goodbyes.** Linux accepts a goodbye or a changed address only from the address already listed, or once the old
   address no longer answers.
6. **What counts as LAN.** On Linux an interface counts only if `/sys/class/net/<name>/device` exists, or it is a bridge or bond with
   such a member. Tests keep injecting the interface list; the end-to-end block uses its existing test switch.
7. **Hidden means closed.** While hidden, the listener is closed on both sides and reopens when visible.
8. **Share dialog delay.** The same 700 ms settle time as the request dialog.
9. **File names in the share dialog**, up to three and `and N more`, prepared for display.
10. **Slow links.** The Android sender writes in 16 KiB pieces under the contract's 1 KiB in 30 s rule.

**Do not touch** — identity, wire format, saving.

**Verification** — as in slice 8b, plus `:app:assembleRelease` and the Node tests. Pass when all pass.

**Line cap and boundaries** — files under 450 lines.

**Context Sync and rollback** — in this slice.

## Slice 9 — docs, site and version

**Files and symbols**

| Path | Action | Sections |
|---|---|---|
| `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts` | edit | next minor version, `versionCode` + 1 |
| `linux/CONTEXT.md`, `android/CONTEXT.md`, `tests/CONTEXT.md` | edit | interfaces, data files, tests |
| `icm/_rules/11-stack-adapters.md` | edit | port 7445, `/api/nearby*`, `_ghostdesk-share._tcp`, limits |
| `icm/docs/features.md`, `site-coverage.json`, `roadmap-todos.md`, `history.md` | edit | feature `beta`, site id `nearby`, TODO 3 step 1 done |
| `site/index.html` | edit | `#next` entry with `data-feature="nearby"` |

**Edit instructions**

1. Set the version to 1.7.0 in all three files and `versionCode` to 9.
2. Describe in `features.md` what the spec's Requirements 1–9 give the user, the limits, and that a name
   without a matching device code proves nothing.
3. Update the Quality Setting feature, the stream presets row and `web/CONTEXT.md` for slice 6b; site text:
   `Choose the resolution, from 360p to 1080p or full size, and 30, 60 or the highest refresh rate.`
   For sharing: `Send files to devices nearby.` / `Computers and phones on the same Wi-Fi find each other. The
   receiver accepts or refuses, with no pairing needed. Linux and Android.`
4. Name `~/.config/ghostdesk/nearby-key.pem` in `linux/CONTEXT.md` as a secret that never leaves the machine.

**Do not touch** — site version numbers and download links until the release.

**Verification** — L and A, and:

```bash
node --experimental-default-type=module --test tests/*.test.mjs
```

```bash
python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py
```

Pass when `fail 0` and the last command exits 0.

**Line cap and boundaries** — every `CONTEXT.md` under 80 lines, rule files under 200.

**Context Sync and rollback** — this slice is the Context Sync; archive at `04-verify`. Rollback: `git checkout --` the listed files.

## Final gated step (approved by the owner with the auto-proceed instruction)

- [ ] Security review of slices 1, 3, 4, 6 and 7 before anything is installed: they open a port to strangers.
- [ ] Site, commit, push, tag, watch the workflows, update the desktop and, if it is connected through
      adb, the Pixel 5. Then test between the two and report what was not tried.

## Risks

- **A new open port.** Any device on the network can reach port 7445. It speaks only this contract, shares no
  code path with remote control, and can be switched off. A firewall on the computer may block it; the
  panel cannot detect that, so the docs must say which port to allow.
- **Impersonation.** Until pairing exists, only the device code tells two devices with one name apart.
- **Phones asleep.** Android may delay discovery with the screen off. The background service and the
  connection check in slice 3 reduce this; the hand test shows how well.
- **Future Android versions** are expected to ask permission for local network access. Raising the
  target SDK above 36 must revisit this.
- **Size.** Nine slices. Slices 1–5 alone give computer-to-computer sharing on Linux and can ship first.
