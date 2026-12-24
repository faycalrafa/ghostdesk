# Changes — nearby sharing, step 1

## Slice 1 — Linux messages and identity

**Files changed**

- Created `linux/src/nearby/tr_nearby_wire.h`, `.c`; `linux/src/nearby/tr_nearby_identity.h`, `.c`
- Created `tests/fixtures/nearby-offer.json`
- Edited `linux/CMakeLists.txt`: two sources, `OpenSSL::SSL`, target `test_nearby_wire`

**Tests added** — `linux/tests/test_nearby_wire.c`

**Deviations** (choices the plan left open)

- The sender name must be 1–63 bytes; a longer or empty one refuses the offer, so senders must shorten
  it at a UTF-8 boundary.
- Text that is not valid UTF-8 refuses the offer. `tr_nearby_offer_build` returns NULL for such a file
  name, and for an offer over 65536 bytes, which 256 long names can reach.
- Control characters include DEL, U+0080–U+009F and an escaped NUL. Bidirectional marks are kept.
- `device` must be present as a string; any string other than `phone` becomes `desktop`.
- `tr_nearby_reply_parse` leaves `reason` empty when it is missing or unknown, and refuses unknown types.
- Signatures the plan did not give: `tr_nearby_id_from_cert(cert, out[17])` and
  `tr_nearby_code(id, out[15])` return bool; `tr_nearby_reply_t` holds the parsed reply.
- Creating the identity takes the `tr_settings` lock, so two processes starting together share one key;
  this leaves a `.lock` file beside it. An identity file open to other users is set back to 0600.

## Slice 2 — Linux announce and browse

**Files changed**

- Edited `linux/src/mdns/tr_mdns.h`, `.c`: own service, instance and TXT entries; `tr_mdns_read_name` public
- Created `linux/src/mdns/tr_mdns_browse.h`, `.c`
- Edited `linux/CMakeLists.txt`: one source, target `test_mdns_browse`

**Tests added** — cases in `linux/tests/test_mdns.c`; `linux/tests/test_mdns_browse.c`

**Port 5353 risk** — settled. With `avahi-daemon`, Chrome and the running GhostDesk holding the port, a
second socket received multicast answers from this computer and from another device on the network.

**Deviations** (choices the plan left open)

- The socket setup moved out of `tr_mdns_start` into `tr_mdns_open_socket(if_ip)`, so browsing opens it
  the same way within its line cap. It now also joins the group on `if_ip`'s interface, for the existing
  announcement too, and fails only when neither join works. Packets are byte-identical.
- `tr_mdns_browse_start` returns a `tr_mdns_browse_t *` for `tr_mdns_browse_stop`, which must not be
  called from `on_found`. This computer's own announcement is reported too; slice 4 filters it by `id`.
- A goodbye holding only the PTR record has no TXT entries: its `id` is read from the instance name
  `GhostDesk <id>`, also when followed by ` (2)`. Only `id` is sure to be meaningful when `gone` is set.
- A missing, invalid or over 63-byte name becomes the `id`; control characters become `_`. `id` is
  lowercased. Any type other than `phone` becomes `desktop`, as in slice 1.
- When a device lists several addresses, the one the packet came from is preferred.
- One packet yields at most 32 devices. Packets from a source port other than 5353 are ignored.

## Slice 3 — Linux send and receive

**Files changed**

- Created `linux/src/nearby/tr_nearby.h`, `.c`, `tr_nearby_receive.c`, `tr_nearby_send.c`,
  `tr_nearby_tls.h`, `.c`, `tr_nearby_guard.h`, `.c`
- Edited `linux/CMakeLists.txt`: five sources, target `test_nearby`

**Tests added** — `linux/tests/test_nearby.c`. Also passed under AddressSanitizer, UBSan and
ThreadSanitizer. Discovery between two instances was checked by hand in the slice 2 namespace: both
seen, hidden, shown again, stopped, second port when 7445 was taken. No kept test covers it until slice 4.

**Deviations**

- `linux/tests/test_nearby.c` has 551 lines, over this slice's 450 and the repository's 500. It carries a
  `cap-exception`, since the plan lists one test file. All source files are under 450.
- The sanitizer command needs `env -u LD_PRELOAD` in this desktop session, which preloads a Qt library.
  `linux/build-asan` was deleted afterwards: `check_caps.py` counts a file CMake generates in it.
- No internal header is listed, so shared internals sit in `tr_nearby.h` behind `TR_NEARBY_INTERNAL`.
- Added `tr_nearby_visible`, `_id`, `_name`, `_port`, `_state_name`, and config fields `hidden` (start
  hidden), `user`, and `err`/`err_cap` (why starting failed).
- Local reasons besides the contract's: `unreachable`, `identity`, `connection`.
- A request withdrawn by its sender, or cancelled here while waiting, also counts toward "three in ten
  minutes"; otherwise repeated ask-and-withdraw would never be stopped. Android should do the same.
- One address may hold 4 connections that have not made a valid request, so one silent device cannot take
  all 8. Connections over a limit are closed without a reply. At most 8 sends run at once.
- A sender that cancels during a transfer appears to the receiver as `failed` with `size`, as the plan's rule
  for an early close says. A receiver that cancels appears to the sender as `cancelled`.
- After its last message the receiver reads and drops data for up to 2 s, so that message is not lost.
- Files are checked before connecting and opened again when sent, so 256 files do not hold 256
  descriptors. A file replaced in between fails with `size`.
- "File too large" and "list over 64 KiB" are refused at once by `tr_nearby_send`.
- A duplicate of a name close to 255 bytes fails with `storage`: the added " (2)" exceeds the limit.
- Devices announced on loopback are ignored unless discovery itself runs on loopback, as in the namespace.

## Slice 4 — host routes, notifications, commands

**Files changed**

- Created `linux/src/host/tr_host_nearby.c`, `linux/src/nearby/tr_nearby_notify.h`, `.c`,
  `tr_nearby_text.h`, `.c`, `linux/src/cli_nearby.c`, `.blocks/nearby-e2e.py`
- Edited `linux/src/host/tr_host_internal.h`, `tr_host.c`, `tr_host_http.c`, `linux/src/cli_commands.h`,
  `linux/src/main.c`, `linux/src/nearby/tr_nearby.h`, `.c`, `linux/CMakeLists.txt`, `.blocks/INDEX.md`

**Tests added** — `linux/tests/test_nearby_notify.c` with a stand-in `notify-send`; two cases in
`linux/tests/test_peers_auth.c`. `test_nearby.c` is split into itself, `test_nearby_peer.c` and
`test_nearby_util.h`, `.c`; its cap exception is gone. The nearby tests also passed under ASan/UBSan and
TSan, and the end-to-end run under ASan/UBSan. Prompt, progress and end were checked by hand with the real
`notify-send` 0.8.3 on a private D-Bus.

**Deviations**

- `tr_nearby_text.h`, `.c` are not in the plan: they hold `tr_nearby_escape`, `tr_nearby_outcome_text`,
  `tr_nearby_size_text` and the moved `tr_nearby_state_name`, so commands and the panel need no
  notification code. `tr_nearby_outcome_text(incoming, state, reason)` is the one function for every reason.
- `test_peers_auth.c` is not listed either; it links `tr_host_http.c` and needed a stub for the new route.
- `notify-send` reads backslash escapes in the body, so `\074` in a file name would become `<` after
  escaping. Backslashes in the body are doubled.
- A notification stays on screen after its `notify-send` is ended. The prompt is therefore shown with `-p`
  first and again with `-r <id>` and the buttons, so the next notice replaces it when it is answered elsewhere.
- Names are escaped in the title too, as the plan says. Desktops that show titles as plain text display
  `&amp;` for a name holding `&`.
- An old `notify-send` without `-p` or `-A` gets a plain notice; the panel or a command answers.
- Transfers under a second show only their result. Refusing with the prompt's button shows nothing more. "Open
  folder" works for 10 minutes.
- Nearby sharing does not start with `up --direct`: that mode has no local access, so nothing could list,
  answer or hide it.
- When it is unavailable the routes answer 503 `Nearby sharing is not available.` A file path that is not
  absolute gets 400.
- `ghostdesk send` refuses a link before `realpath` would follow it, as the specification asks. Text shaped
  like a code is compared only with codes, since a device could name itself like another one's code. Names ignore
  letter case. Interrupting the command cancels the transfer.
- The end-to-end block also uses a mount namespace with an empty `/run`, out of reach of the real tailscaled
  and D-Bus.

## Slice 5 — panel list, prompt, drop

**Files changed**

- Created `linux/src/panel/tr_panel_nearby.h`, `.c`, `tr_panel_nearby_view.c`, `tr_panel_drop.h`, `.c`
- Edited in `linux/src/panel`: `tr_panel_state.h`, `.c`, `tr_panel_view.h`, `tr_panel_layout.c`,
  `tr_panel_render.c`, `tr_panel_internal.h`, `tr_panel_events.c`, `tr_panel_wayland.c`, `tr_panel_actions.c`,
  `tr_panel_runtime.c`, `tr_panel_peers.c`; `linux/CMakeLists.txt`

**Tests added** — `linux/tests/test_panel_nearby.c`, also passed under ASan/UBSan. Checked by hand: a drop, a
folder and a clipboard offer against a small stand-in compositor and host under ASan/UBSan; the fuzz mode
(4 seeds, 1500 steps each) in a virtual KWin without network, since it presses Stop and Copy. One seed
also ran under ASan/UBSan. A drop from Dolphin is still to be tried by hand.

**Deviations**

- `tr_panel_nearby_view.c` is not in the plan: it holds the drawing, to stay under the line cap.
- `tr_panel_runtime.c` and `tr_panel_peers.c` are not listed. The preview now uses the panel's preferred height,
  or two of the three row kinds would be out of sight, and the fuzz mode also clicks nearby rows. The peer
  probe counted only computers when limiting the scroll position; it now counts every row.
- The section header has a switch `Visible to nearby devices`, hidden when the host has no nearby sharing.
- "No devices found" is a fourth row kind, so it also shows beside sessions and Tailscale computers.
- `drop_row` is the device's id, `nearby_drop_id`, in the state: rows can move while files are dragged.
- How a followed transfer ended is a toast, "name: sentence". Toasts may now take two lines and 320 bytes.
- Accept, Refuse and Cancel ignore clicks for 0.5 s after rows have moved, and a refresh that moves rows drops
  a press in progress. Otherwise a click could accept another device's files.
- The drop worker is joined, not detached, and stops reading when the panel closes; closing can wait up to 5 s
  for the host to answer. The drag is reported finished once the list has been read.
- If any dropped entry is not a file on this computer, nothing is sent and a toast says so.
- `tr_panel_local_http_request` had a fixed 1280-byte request; it now sends bodies of any length.

## Slice 6 — Android messages, identity, transfer

**Files changed**

- Created in `android/app/src/main/java/com/ghostdesk/android/nearby`: `NearbyWire.kt`, `NearbyIdentity.kt`,
  `NearbyTransfer.kt`, `NearbyReceive.kt`, `NearbyGuard.kt`
- Edited `android/app/build.gradle.kts`, `android/gradle/libs.versions.toml`, `.blocks/nearby-e2e.py`, `.blocks/INDEX.md`

**Tests added** — `NearbyTest.kt`, `NearbyTestPeer.kt` (helpers) and `NearbyInteropTest.kt` in `src/test`;
`NearbyIdentityTest.kt` in `src/androidTest`. `nearby-e2e.py --android` runs the Kotlin code against the real
Linux host in the isolated network: send, receive, refuse and cancel in both directions.

**Still open: the Pixel 5.** It was not on adb and refused its last known ports, so the device test ran on a
temporary Android 14 emulator (x86_64, software Keystore) and passed. A hardware-backed key is unproven until
`connectedDebugAndroidTest` passes on the phone. Nothing was installed on or removed from the phone. The Keystore
key with Android's own TLS has not talked to the Linux host either; the end-to-end run uses desktop Java.

**Deviations**

- `NearbyReceive.kt` and `NearbyGuard.kt` are not in the plan: one file would pass the 350-line cap. The test
  helper and the end-to-end test are extra files too.
- `sendFiles` and `receiveFiles` take an address or an accepted socket instead of bare streams, so the id check
  and the closing cannot be forgotten. Files, clock and callbacks are passed in, and no Android class is used.
- `NearbyGuard` also holds the limits on connections and waiting requests. The caller gets a `Visit` from
  `enter(address)` before it starts a thread, and `receiveFiles` closes it.
- Only `NearbyIdentity.load()` uses the Keystore. A key that exists but cannot be read gives `identity` and is
  not replaced. Each connection has its own TLS context, so sessions are never resumed.
- Java cannot tell a goodbye from a cut connection reliably, so either one while waiting for a reply appears
  to the sender as `cancelled`. Linux separates the two.
- After the last byte the receiver listens 0.1 s more, to notice a sender that sends too much.
- The clock defaults to `System.nanoTime()`, which stops while a phone sleeps: slice 7 should pass
  `SystemClock::elapsedRealtime`. A `NearbyStore` should throw `NearbyException("space")` when the disk is full.
- Names keep bidirectional marks in the request, as on Linux; `nearbyFileName` removes them, and folders, when saving.
- The debug app is now `com.ghostdesk.android.debug`, next to the normal one and with the same label. The
  release id is still `com.ghostdesk.android`, read from the built APK.

## Slice 6b — resolution and refresh menus

**Files changed**

- Created `web/quality-menus.js`
- Edited `web/quality.js`, `panel-stream.js`, `session-controls.js`, `panels.js`, `session.js`, `app.js`, `dock-menu.js`,
  `index.html`, `controls.css`, `surfaces.css`, `dock.css`, `i18n.js` and the eight files in `web/i18n/`
- Edited `linux/src/host/tr_host_offer.c`, `tr_host_sessions.c`, `linux/CMakeLists.txt`, `.blocks/live-fps.py`

**Tests added** — `quality.test.mjs` rewritten, also drives the menus with stand-in elements; `control-center.test.mjs`
checks the new strings; `test_host_media_wire.c` posts ten `steady` and preset combinations to the real offer and
`/stream` handlers. Also checked in a browser by hand: choosing, Data Saver on and off, German, Portuguese, French, Japanese.

**Deviations**

- Not in the file list: `linux/CMakeLists.txt` (the host test now links the two route files), `surfaces.css` (unused
  rule removed) and `dock.css` (menu labels wrap onto a second line; "Central de controle" was cut off).
- `renderQualityMenus` also receives `h`, `switchRow` and an optional `getFps`. Importing the first two would be a cycle.
- On the connection card the menus stay in the page while the rest is redrawn, so a status update cannot close an open menu.
- For Auto the description shows the real rate and limit in the Control Center. The connection card does not know the
  rate yet, so it shows "Auto (max)" without a limit. Native shows only its description, also at 30 and 60.
- `quality` inside old per-display settings is read after `ghostdesk.quality` and before the old Data Saver value.
- Menus in the Control Center had lost their arrow; it is back, also on the codec menu.
- `live-fps.py` now gives its viewer a 1920x1200 screen. A desktop viewer never asks for more than its own screen, so
  the default headless one held 1080p at 1280x800.
- This desktop is 16:10, so the pictures are 576x360, 1152x720 and 1728x1080: the largest that fit each box.

## Slice 7 — Android discovery and background service

**Files changed**

- Created in `android/app/src/main/java/com/ghostdesk/android/nearby`: `NearbyDiscovery.kt`, `NearbyStorage.kt`,
  `NearbyHub.kt`, `NearbyService.kt`, `NearbyNotifications.kt`
- Edited `AndroidManifest.xml`, `data/Models.kt`

**Tests added** — `NearbyHubTest.kt` in `src/test`; `NearbyHubDeviceTest.kt` in `src/androidTest`. On the Pixel 5
(Android 14) the phone sent itself a file through the real service, notification buttons and Downloads, refused a second one, kept
receiving after the app closed, and stopped with `Turn off`. A stand-in device was seen after 0.9 s, hidden 19 s after it
stopped answering, listed again 20 s after it returned.

**What slice 8 must do**

- Take settings from `NearbyHub.settings(context)` in `HubViewModel`. A second `SettingsRepository` would overwrite changes.
- Call `NearbyHub.appStarted(context)` in `onStart` and `appStopped()` in `onStop`. Until then nothing starts sharing.
- Changing a setting is enough: the hub starts and hides by itself. Use `send` (its text says what is wrong), `answer`, `cancel`,
  `dismiss`; `nearbyOutcome`, `nearbySize`, `nearbyPlain` and `nearbyFileLines` give the texts. `state == null` means waiting.

**Not proven**

- Discovery between the phone and a computer: they were on different networks. No other real device was seen.
- Android 8 to 13 (resolving one at a time, and the app's own folder below 10), a real restart of the phone, Android 15 and newer.
- The one run on an emulator timed out while finishing the transfer. The computer had no free memory then; the cause was not
  confirmed. The same test passed on the phone in 4 of 4 runs after its first one, which failed because Android clears an app's
  notifications a few seconds after installing it. The same may hide the "Ready" notification just after an app update.

**Deviations**

- `NearbyStorage` implements slice 6's `NearbyStore`, so `finish` and `abort` are `commit` and `discard` of its `Saver`.
- `NearbyService` also runs during a transfer when the setting is off, as `Transferring files` without `Turn off`, and ends with
  it. Otherwise leaving the app would cut the transfer. New requests are refused as `hidden` meanwhile.
- Leaving the app counts 2 s later, so turning the screen ends nothing.
- Devices are looked for only while the app is open. In the background the phone only announces itself and listens. Without the
  multicast lock, some phones may then answer a computer that starts looking later slowly or not at all.
- Every 20 s listed devices are checked with a connection, as on Linux: Android may keep a vanished device for over an hour.
- `NearbyActionReceiver` handles the notification buttons, so a tap never has to start a service. `Accept` needs an unlocked phone.
- The boot receiver also reacts to an app update, which would otherwise end background receiving. It is not exported.
- Files to send must be `content:` links of other apps: a `file:` link could name this app's private files.
- Android puts its own number behind a name that is taken. Below Android 10 the result names the folder and opens the app.
- An unknown device type is listed as a desktop, as on Linux.

## Slice 8 — Android screens and Share menu

**Files changed**

- Created `ui/nearby/NearbySection.kt` and `ui/share/ShareTargetDialog.kt` in `android/app/src/main/java/com/ghostdesk/android`
- Edited `MainActivity.kt` (286 to 147 lines), `AppNav.kt`, `ui/hub/HubScreen.kt`, `ui/hub/HubViewModel.kt`, `ui/settings/SettingsSheet.kt`

**Tests added** — `NearbyScreensTest.kt` in `src/test`: saved computers listed once, which transfers are shown, titles. On the
Pixel 5 a temporary driver, since deleted, announced two stand-in devices and sent requests. A request survived Back, a tap
outside and turning the screen. A shared file was still read when it was accepted after the app's screen had closed. Turning the
screen neither lost an open share nor sent it twice.

**Not proven** — a real second device, the picker's result after turning the screen, sending to a saved computer that is online,
Recents and process death, and Android versions other than 14.

**Known gap, not from this slice** — `FileTransferService` does not pass on the right to read shared files, so an upload to a *saved*
computer may still fail if the app's screen closes before a file is opened. `NearbyService.lend` shows the fix. The file is not in this slice.

**Deviations**

- With one saved computer the app looks for nearby devices for up to 2 s before it sends a shared file. The list is always empty when the
  Share menu starts the app, so sending at once would never offer one. Shared text is still sent at once.
- `ShareFlow`, next to `ShareTargetDialog`, decides between asking and sending. Once it asks, it never sends by itself.
- The waiting share and the device being picked for live in `HubViewModel`. An intent is read again only if its share still waited when
  Android ended the app; one repeated by Recents is ignored.
- `Auto-reconnect` no longer opens the viewer over a waiting request or share, nor when the screen is only turned.
- A request ignores its buttons for 0.7 s, and after an answer, so a tap meant for something else cannot accept it. Its total size is above
  the file names, where a small screen does not cut it off. Several requests are shown one by one, oldest first.
- The section shows this phone's own code: without it the other person has nothing to compare.
- Transfers are at the top of the Hub, as uploads are, with the three newest results until dismissed. A received file offers `Open Downloads`.
- `NearbyScreensTest.kt` is an extra file. Whole settings rows can now be tapped, so each switch is read out with its name.
- Only literal addresses are compared with saved computers. One saved by name, or by its Tailscale address, can also appear under `NEARBY`.
- The viewer does not count as the app being open, because it was not to be touched. The phone is hidden there unless `Receive in the background` is on.

## Slice 8b — fix the security findings

Every test below was seen failing before the fix. Where a test needs a function or parameter the old code lacked, a
stand-in with the old behaviour was added first. "Emulator" is a temporary Android 14 one, since removed.

| Finding | Seen failing on the old code | Now |
|---|---|---|
| 1 Nested JSON | `StackOverflowError`, on the computer and the emulator | refused as `invalid`; no error leaves the receiving thread |
| 2 Endless TLS records | cancel, timeout and stop took 3 s (as long as the flood), also in the offer and while saving | cut off after 100 reads without data |
| 3 Forgeable codes | a new signature gave a new id; RSA, P-384, compressed and explicit keys were accepted | id from the key alone; the four are refused |
| 4 Slow sender | cancel, offer, answer, saving and the sender's own wait did not end; one byte at a time was never idle | `NearbyWatchdog` closes the link; 1 KiB per 30 s on both sides |
| 5 Faked code | the fake stood before the real code; hidden characters were kept | code and size first; one cleaning function per language |
| 6 Announced addresses | Linux used the address in the packet, Android any private one | the packet's source; the phone's own networks |
| 7 Who may connect | other subnets and 100.64/10 were accepted | own Wi-Fi or Ethernet subnets and loopback |
| 8 Fair limits | a second request, a fourth connection and a ninth device from one address were accepted | refused |
| 9 Locked phone | the choice between accepting and opening the app did not exist | `Accept` opens the app below Android 12 |
| Uploads to a saved computer | the service's intent carried no right to read (emulator) | `lendFiles`, shared with `NearbyService` |

**Files changed**

- Created `linux/src/nearby/tr_nearby_devices.c` (device list and discovery, moved out of `tr_nearby.c`), `NearbyWatchdog.kt`
- Edited all other files the slice names except `tr_host_nearby.c`, whose buffers follow the constants, and `tr_nearby_wire.*`; also
  `tr_panel_state.h`, `tr_panel_drop.c` (id buffers), `linux/CMakeLists.txt`, `android/app/build.gradle.kts`, `FileTransferService.kt`

**Tests added** — `linux/tests/test_nearby_hostile.c`; `NearbySecurityTest.kt` and, with `NearbyTest.kt` and `NearbyTestPeer.kt`, the folder
`android/app/src/sharedTest`, which runs on the computer and on a device; `FileTransferGrantTest.kt`; a disguised file name in `nearby-e2e.py`;
`tests/fixtures/nearby-device.pem` and `nearby-refused.pem` (certificates only, no keys). `test_nearby` runs single tests by name.

**Not proven**

- The Pixel 5 left adb during the slice and refused its last port, so its hardware Keystore has not been tried with the new id. The
  emulator ran every device test, with Android's own TLS.
- Finding 9 on a real phone below Android 12: only the decision is tested.
- An upload to a saved computer after the screen closed: only the intent is tested. The same way of passing the right on was seen working
  for nearby sharing in slice 8.

**Deviations**

- The sender's name stays the heading of a request, above the code and size, in the notification, the panel and the app. On the
  command line, which has one line, the code and size come before the name.
- The address must be in a private or link-local range as well as in an own subnet, so Wi-Fi with public addresses does not work, as before.
  A phone that is itself the hotspot does not see its guests' network as its own, so they cannot connect to it.
- Container and virtual machine bridges are left out by name, also `podman`, `lxcbr`, `vmnet` and `vboxnet`.
- Android does not tell where an announcement came from. A hostile device can announce addresses of others on the same network and fill
  the list that way; connecting still checks the key.
- `identity` is what a sender sees. A receiver closes the connection without a word, since the protocol has no such reason.
- The cleaning also drops other invisible characters and joins runs of any blank characters into one space, which could push text out of
  sight. An empty result is shown as `?`. The program's JSON keeps names as sent.
- `ghostdesk send --to` compares names as shown too, so a look-alike with hidden characters makes the name ambiguous and the code necessary.
- The watchdog closes 0.5 s after a deadline or cancel, so that an honest device still gets its goodbye or reply.
- Time spent on the receiver's own disk does not count as idle. A read blocked by pieces of one record also counts toward the 100.
- After an answer Linux still drops what arrives for up to 2 s, as before; stopping interrupts that.
- Devices running a build from before this slice have another id and cannot exchange files with newer ones. None was released.

## Slice 8c — fix the second review

Every test below was seen failing first. Where a test needs a function the old code lacked, a stand-in with the old behaviour was added.

| Finding | Seen failing on the old code | Now |
|---|---|---|
| 1 Code in a name | shown as is, on Linux and Android; the Android dialog had `Code 3F2A-91BC-44D0-E857 · Mum wants to send 1 file` as heading | fixed heading, code, size, quoted name, files; codes in names become `…` |
| 2 `file:` and own links | both reached the share dialog (emulator); a single saved computer got the share without a tap | refused before any target; always a tap |
| 3 Covered dialogs | a request was accepted through a covering window (emulator, touches with Android's flags) | ignored, with a notice; overlays hidden from API 31 |
| 4 Display cleaning | the characters and four marks in a row were kept | removed; at most two marks |
| 5 Forged goodbyes | a goodbye from another address removed the device | only the listed address counts, or a silent one |
| 6 What counts as LAN | `zt0`, `tun0` and a VLAN counted; `br-lan` with a real card did not | hardware, or a bridge or bond holding some |
| 7 Hidden means closed | the port stayed open, on Linux and on the emulator | closed; reopens when visible |
| 8 Share dialog delay | a tap at once chose a target (emulator) | 0.7 s, again whenever the rows or names change |
| 9 File names when sharing | not shown | up to three, then `and N more` |
| 10 Slow links | 64 KiB pieces | 16 KiB pieces |

**Files changed**

- Created `linux/src/nearby/tr_nearby_marks.h` (combining marks, generated from Unicode data), `NearbyNames.kt` (moved out of
  `NearbyNotifications.kt`), `ui/nearby/SafeDialog.kt`
- Edited in `linux/src`: `nearby/` (`tr_nearby.*`, `_devices`, `_guard`, `_notify`, `_receive`, `_text`), `cli_nearby.c`, `panel/tr_panel_nearby.c`,
  `panel/tr_panel_nearby_view.c`, `panel/tr_panel_state.h`
- Edited on Android: `NearbyHub.kt`, `NearbyNotifications.kt`, `NearbyStorage.kt`, `NearbyTransfer.kt`, `NearbySection.kt`, `ShareTargetDialog.kt`,
  `MainActivity.kt`, `FileTransferService.kt`, `AndroidManifest.xml`
- `.blocks/nearby-e2e.py` (new request text, closed port), `features.md`, both `CONTEXT.md` files, the spec's Safety section

**Tests added** — `NearbyPromptTest.kt` (computer and device), `NearbyDialogTest.kt` (device); new cases in `test_nearby*.c`, `test_panel_nearby.c`
and `NearbyHubDeviceTest.kt`. The panel (460 and 380 px wide) and the Android dialogs were rendered with the hostile and the longest name
and looked at. `Mum's PC 2024` is unchanged.

**Not fully fixed or not proven**

- Finding 10: each 16 KiB piece must leave within 30 s, about 0.5 KB/s. The contract's 1 KiB in 30 s cannot be measured inside a blocked write.
  After the last byte both senders still wait only 30 s for the result, so a very slow link with full buffers can still fail there.
- Finding 3 was tested with touches carrying Android's flags, not with a real overlay app. That overlays really disappear was not seen.
  On the old code only the request dialog was seen accepting a covered tap; the share dialog was checked after the fix.
- Finding 1: letters that look like a digit (`O` for `0`), and groups joined by dots or underscores, are not recognised as a code.
- Finding 5: whoever is listed first under an id keeps the place while it answers. Its key is still checked, so files cannot go to it, but the
  real device is not reachable meanwhile.
- The Pixel 5 was not on adb. The device tests ran on a temporary Android 14 emulator, since removed.

**Deviations**

- Also hidden: 16 or more hex digits in groups of other sizes, digits in mathematical alphabets, and Greek and Cyrillic letters that look like
  A to F. Groups of four count only when nothing hexadecimal is attached, or `20241231-2359` in a file name would be hit.
- Quotes inside a quoted name become `'`, so the name cannot seem to end early.
- In the panel, size moves to the third line when the row is too narrow, and Accept and Refuse are stacked in most widths. At the smallest
  width the heading is shortened at its end; the code never is.
- `tr_panel_state.h`, the manifest and the end-to-end block are not in the slice's list. The first holds two new text fields, the second the permission.
- A share with one refused link is refused as a whole.
- An unanswered claim about another address is checked at most every 5 s for each device, so false ones cannot cause endless connections.
- A VPN's address is no longer announced when the VPN owns the multicast route. VLAN interfaces do not count.
- Changed expectations: names made of 60 digits now use letters, since such digits are hidden; sending to a hidden device ends as
  `unreachable`. The `hidden` refusal is still tested on a connection opened before hiding.

## Slice 9 — docs, site and version

**Files changed**

- `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts`: 1.7.0, `versionCode` 9
- `linux/CONTEXT.md`, `android/CONTEXT.md`, `tests/CONTEXT.md`, `web/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`
- In `icm/docs`: `features.md`, `site-coverage.json`, `roadmap-todos.md`, `history.md`, `nearby-sharing-draft.md`
- `site/index.html`: `#next` section after 1.6.0; download links and version unchanged. `README.md`

**Tests added** — none; `site.test.mjs` and `version.test.mjs` cover this slice.

**Deviations**

- `README.md` and `nearby-sharing-draft.md` are not in the slice's file list; the orchestrator asked for both.
- The release tests require `#next` to be moved into "What's new" and removed when 1.7.0 is released.
- Both Linux build folders had an old version in their CMake cache (1.6.0 and 1.4.2, set with `-DGHOSTDESK_VERSION`, as
  `scripts/build-local-deb.sh` does), which overrides `linux/CMakeLists.txt`. The cached value was removed and both were rebuilt; they now report 1.7.0.

**Left for the release** — `site/img/phone-connect.webp` and `phone-control-center.webp` still show the old quality buttons, which is right for 1.6.0 only.

## Small fix after the first verification

- `tr_panel_nearby.c`, `tr_panel_nearby_view.c`, `tr_panel_{layout,render}.c`, `tr_panel_{state,view}.h`: this computer's own code
- `tr_nearby_text.c`, `NearbyNames.kt`: codes joined by other signs are hidden, ordinary names are not
- Tests: `test_panel_nearby.c`, `test_nearby_notify.c`, `NearbyPromptTest.kt`
- `icm/docs/features.md`, `site/index.html` and its two phone screenshots
