# Changes

## Slice 1 — Linux answers hello and accepts Tailscale

- Wire: `tr_nearby_hello_t`, `tr_nearby_message_type`, and `tr_nearby_hello_parse` / `tr_nearby_hello_build`, whose `answer`
  flag selects the reply form. A hello without all three of name, device and port counts as anonymous (`port` 0).
- Guard: `tr_nearby_tailnet_t` (at most 64 peers), `tr_nearby_in_tailnet_range`, `tr_nearby_is_tailnet`, and the test hook
  `tr_nearby_test_tailnet_range`.
- `tr_nearby.{h,c}`: optional `tailnet` callback in the config, `own_tailnet_ip` (guarded by the lock) in the instance.
- Receive: `may_connect` sends 100.64/10 only through the Tailscale rule. The listening thread calls the callback when a
  connection arrives at a 100.64/10 address that is not the known one, at most every 5 s. `answer_hello` replies within 10 s.
  `introduced` receives a complete asker and drops it: slice 2 stores it there.
- Not connected yet: `tr_host_nearby.c` sets no `tailnet` callback, so a running host still refuses Tailscale.
- Tests added: hello cases in `test_nearby_wire.c`; new `test_nearby_tailnet.c` (10,000 random frames over real
  connections); fixture `tests/fixtures/nearby-hello.json`, one message per line: full, then anonymous.
- Also changed: `linux/CMakeLists.txt`.
- Deviations: none.

## Slice 2 — Linux asks devices, uses both routes

- New `tr_nearby_tailnet.c`: the search thread (`tr_nearby_tailnet_main`), `ask_one`, `tr_nearby_looking`,
  `tr_nearby_through_tailnet`. It runs when discovery is on and there is a `tailnet` callback. Before a hello or an offer goes to
  a Tailscale address, the connection must leave from our own Tailscale address.
- Devices: `tr_nearby_route_t routes[2]`; `tr_nearby_heard`, `tr_nearby_missed`, `tr_nearby_set_own_tailnet`. A name told over
  Tailscale, where the key is checked, is not replaced by an announced one.
- Receive: `introduced` stores the asker; a hello from the local network is answered but not stored.
- Send: `reach`, `reach_any`. The 2 s for `lan` cover connecting and the handshake, and apply only when a `tailnet` route
  remains; otherwise the limits are as before (5 s and 10 s).
- Host: `on_tailnet` callback, `"via"` for devices and transfers, `tr_nearby_looking` on GET.
- Texts: ` · Tailscale` after the code. In a panel request it starts the size field, so that a narrow panel moves it to the next line.
- While someone looks, phones too are asked every 10 s, as the plan says; the spec's edge case says at most every 5 minutes.
- Limit: `tailscale status` cannot be interrupted. If tailscaled hangs at that moment, shutdown waits for its 5 s limit, not 1 s.
- Tests added: new `test_nearby_routes.c`, linked into `test_nearby_tailnet`; notification and panel texts.
  `on_tailnet` itself (which peers are skipped) has no automated test, and nothing was tried on the real Tailscale network.
- Deviations: two files the slice does not list. `linux/CMakeLists.txt` builds the new source, and `test_nearby_routes.c`
  keeps `test_nearby_tailnet.c` under its line cap.

## Slice 3 — Android hello, routes and rules

- Gate: the debug app on the Pixel 5 (locked, dozing) accepted a connection from this computer; the local
  address was the phone's own Tailscale address, which `LinkProperties` of the VPN network also gives. With the final code it
  answered a complete hello the same way.
- New `NearbyTailnet.kt`: `ownTailnetAddress`, `tailnetHost`, `savedTailnetHosts`, `askHello`, `mergedDevices`, `NearbyTailnet`.
- Wire: `NearbyHello`. Guard: `enter(peer, local)`, `isTailnetAddress`, `isOverTailnet`. Receive: a hello is answered within
  10 s and reported through `NearbyEvents.onHello`.
- `NearbyDevice.routes` of `NearbyRoute`, `lan` first; `address` and `port` give the first one. `sendFiles` over routes: 2 s for
  a route while another remains, no second try once the request is sent.
- For slice 4: `NearbyRoute.host` is the saved computer's host that was asked; `NearbyTransfer.overTailnet` says how a request arrived.
- `NearbyTransfer` moved from `NearbyHub.kt` to `NearbyTransfer.kt` to keep the hub under its cap (348 lines).
- Routes keep no public "last worked" time: discovery's probe and the count of missed checks decide instead.
- `askHello` repeats the few TLS client lines of `NearbyIdentity.kt`, whose `nearbyConnect` needs a known id; that file is not
  in the slice.
- Limit: `HubViewModel` has its own `MachineRepository`, so the hub reads the file again when it changed, at least 1 s
  later. A save in the very moment of that read could be lost (Android's `AtomicFile`). Slice 4 edits `HubViewModel` and could share one.
- Tests added: `NearbyTailnetTest.kt`, `NearbyTailnetDeviceTest.kt`. `nearby-e2e.py --android`: Android asks the real host. The
  other way the script sends the shared message with the host's key: the host's own search needs a trusted Tailscale
  program, which the isolated network has not. That direction is not tested with the host's own code.
- Deviations: none in files.

## Slice 4 — Android labels and saved computers

- `nearbyWithoutSaved` replaces `unsavedDevices`: it compares every route's address, and the saved host that was asked
  (`NearbyRoute.host`), which covers `.ts.net` names. The id counts only while that computer answers over Tailscale; nothing is stored.
- `NearbyNotifications.kt`: `nearbyVia`, `nearbyCodeLine` (list and share dialog), `nearbyRequestLine` (notification). The
  request dialog shows ` · Tailscale` on its code line; the order of its lines is unchanged.
- `MachineRepository.shared(context)` gives out the only instance; the constructor is private. Reading and writing the file
  moved behind the small `Store` interface, so that a test can run without Android. The file format is unchanged.
- `savedTailnetHosts` reads the shared list instead of the file. `NearbyHub.kt` passes it on (349 lines).
- New empty text in the app, the panel and the command line. `AppNav.kt` and `MainActivity.kt` needed no change.
- Tests added in `NearbyScreensTest.kt`: hiding by address, by hello and by `.ts.net` name; the label; the shared repository.
- Not run, the Pixel 5 is locked: screenshots of the debug app in light and dark, and tests on the device.
- Deviation, not made: line 150 of `linux/tests/test_panel_nearby.c` expects the old empty text, and the slice does not list
  that file. With `No devices found nearby` there, a copy outside the repository passes.

## Slice 6 — file manager menu

- New `tr_nearby_menu.{h,c}`: one thread writes the entries, at most once a second and only files that differ. Scripts carry a
  marker line, so other people's files in the folder, even with a device's name, stay as they are.
- Devices: config callback `on_devices(user)`, called without the lock when what `tr_nearby_devices` returns has changed. The host
  then reads the list under its own lock, so an older list cannot replace a newer one.
- Labels: if the last code group does not tell two entries apart, because a name imitates it, the whole code follows.
- Dolphin: `X-KDE-Protocols=file` and `X-KDE-Priority=TopLevel`, so that the entry is in the menu itself.
- Command: a program in a folder named `bin` is the installed one; one started from the update folder uses `ghostdesk` from `PATH`,
  which starts the newest version. Any other program counts as a test host and needs `XDG_DATA_HOME`. A command path with
  quotes, `$`, `%`, a backslash or a backtick gives no menu.
- `tr_nearby_notify.c` is unchanged: it already reports the end of a send that no terminal follows.
- Checked in the real Dolphin 26.12, in a nested KWin with scratch folders: shown for files and not for a folder, hostile names as plain
  text, and the chosen entry ran its command with the right code and file. With two isolated hosts the entry's command sent a file.
- Limits: errors before a request starts (device gone, a link or a folder chosen) go only to standard error, so from the menu nothing is
  seen. After a crash the entries stay until the next start. Two hosts with the same data folder replace each other's menu.
- Not checked in a real program: GNOME Files and Nemo, which are not installed here.
- Tests added: `test_nearby_menu.c`. `desktop-file-validate` rejects `Type=Service` in every Dolphin menu, so the test checks
  a copy with another type.
- Deviations: none.

## Slice 5 — docs, site and version

- Version 1.8.0, `versionCode` 11; site section `#next` after 1.7.1. The site's version and download links are unchanged.
- Docs as listed in the slice, plus the file manager menu and `ghostdesk send --notify`, which removes the first limit noted under slice 6.
- `nearby-sharing-draft.md`: step numbers corrected, "Step 2 as built" added, delivery order with the owner's passkey (1.9.0).
- The docs say that GNOME Files and Nemo were tested only through their script files, and that no file has gone over Tailscale
  between real devices yet. `history.md` says "not yet released". Update these after the hand test and at release.
- Tests added: none.
- Deviation, not made: `README.md` (lines 26 and 54) still names only Wi-Fi and wired networks and not the menu; the slice does not list it.

## Slice 7 — fixes from the security review

- Menu: every label ends with the whole code. Mark `# Made by GhostDesk, which also removes it. Port N.` in every file; another
  port counts as a running host when it accepts a connection on loopback. A second host looks again every 10 s and takes over
  by itself. New `tr_nearby_menu_files.{h,c}` (files and whose they are) keeps `tr_nearby_menu.c` under its cap.
- Routes, Linux: `may_move_locked`. Another address is refused until the listed one has missed a hello; a refused one makes the
  listed one be asked within a minute, phones too. Android: `NearbyTailnet.choose` holds one address per device, also against a saved computer's.
- Arrival: `tr_nearby_arrived_where` reads the interface of an accepted socket (`IP_PKTOPTIONS` with `IP_PKTINFO`), without
  privileges. Unknown counts as wrong. So `features.md` does not need to refer to Tailscale's firewall rules.
- Hidden: a new key and certificate for each question, on both platforms (`throwaway_context`, `throwawayIdentity`).
- `tailnet` callback: third argument `stop`; called on the search thread only. `tr_tailscale_query_cancellable`. The listening
  thread refuses a connection at an unknown address of the range and wakes the search, which reads again at most every 5 s.
- `GET /api/nearby?follow=1` does not count as looking; an older host ignores the difference.
- Tests added: `test_nearby_relay.c`, `test_nearby_arrival.c` (own networks through `unshare`, skipped where not allowed),
  `test_host_nearby.c`, `NearbyTailnetSearchTest.kt` (split from `NearbyTailnetTest.kt`); cases in `test_nearby_menu.c`,
  `test_nearby_routes.c`, `test_tailscale.c`. `test_nearby_pair.{h,c}` holds what two test files share. Each fix was taken
  out once in a copy, and its test then failed.
- `test_nearby_menu` now takes 43 s, as it waits for the real 10 s pauses.
- Limits: a relay that is asked before the real address, or while that one misses a hello, is listed until it misses one itself.
  Files stay encrypted for the real device. Android needs IPv6 in Tailscale to recognise it.
- Deviations: the new files above, which the slice does not name one by one.
