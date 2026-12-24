# Master plan — nearby sharing, step 1

- Run slug: `nearby-sharing-wifi`
- Spec: [`nearby-sharing-spec.md`](nearby-sharing-spec.md)
- Status: auto-approved 2026-12-24 (auto-proceed), queued. It moves to `icm/specs/02-plan/output/master-plan.md` with the spec when the
  Bluetooth controller run is archived. Then recheck the named symbols and the version, because
  that run changes both.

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

**Identity.** An EC P-256 key with a self-signed certificate, kept for good. `fingerprint` is the
SHA-256 of the DER certificate. `id` is its first 16 lowercase hex digits. The device code is the first
12 digits as `XXXX-XXXX-XXXX`, uppercase.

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

- [ ] Slice 1 — Linux messages and identity
- [ ] Slice 2 — Linux announce and browse
- [ ] Slice 3 — Linux send and receive
- [ ] Slice 4 — host routes, notifications, commands
- [ ] Slice 5 — panel list, prompt, drop
- [ ] Slice 6 — Android messages, identity, transfer
- [ ] Slice 7 — Android discovery and background service
- [ ] Slice 8 — Android screens and Share menu
- [ ] Slice 9 — docs, site and version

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

1. Raise the version to the next minor one above the last release, in all three files.
2. Describe in `features.md` what the spec's Requirements 1–9 give the user, the limits, and that a name
   without a matching device code proves nothing.
3. Site text: `Send files to devices nearby.` / `Computers and phones on the same Wi-Fi find each other. The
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

## Final gated step (fresh explicit approval required)

- [ ] Security review of slices 1, 3, 4, 6 and 7 before anything is installed: they open a port to strangers.
- [ ] Install on this computer and the Pixel 5, and do the spec's hand test together.
- [ ] After it passes: site, commit, push, tag, watch the workflows, update the desktop.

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
