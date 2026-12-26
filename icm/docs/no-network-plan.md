# No shared network — plan for 2.1.0

Status: historical. Built as 2.1.0 (not yet released); the contracts as implemented are B1 to B6 in
[`nearby-services.md`](nearby-services.md), and the run is archived in
[`../_archive/runs/2026-12-26-no-network/`](../_archive/runs/2026-12-26-no-network/02-plan/master-plan.md).

## Goal

Two devices without a common Wi-Fi and without Tailscale find each other over Bluetooth. Pairing, chat, remote
control, walkie-talkie and small files work over Bluetooth alone. For large files, shared folders and the screen,
one of them opens a Wi-Fi network of its own for as long as it is needed.

The idea comes from `~/perso/open-quickshare`; no code of it is used, there is no Rust, and it does not talk to
Quick Share. Keys, accounts, friends and permissions are GhostDesk's own, unchanged.

## What was learned, and what is decided

| Topic | Decision | Reason |
|---|---|---|
| Finding | Bluetooth LE advertisement with 10 bytes of our own | Fits a plain advertisement, which every phone can send |
| Connection | L2CAP channel (LE CoC), its number is in the advertisement | Skips the slow GATT search; Android 10 and newer, Pixel 5 included |
| Encryption | The TLS of nearby sharing on top, both keys proved | Bluetooth pairing is never needed, no system window appears |
| Fast path | The computer opens a hotspot with `nmcli`; else the phone opens `LocalOnlyHotspot` | One mechanism instead of Wi-Fi Direct and hotspots; this computer's Wi-Fi card can do it (`WIFI-PROPERTIES.AP: yes`) |
| Moving over | No stream is moved. The new network is simply one more route to the same device | Transfers, folders and the screen work on it as on any LAN |
| Joining on Linux | A hidden profile made at once, no scan | A fresh network is often not in the scan list yet (lesson of `hotspot.rs`) |

Not decided by reading but by slice N1, first of all: whether Android's TLS runs on a Bluetooth stream.

## Contracts

**B1 — Advertisement.** Service data under `000b8e9e-40eb-476e-93cd-23d27e4d3d17`: `[1 version = 1][2 channel number][1 flags][6 hint]`,
big-endian. Flags: 1 a computer, 2 open to strangers (`who` = `everyone`), 4 can open a Wi-Fi network. Hint: the first 6 bytes of
HMAC-SHA-256 with a key made from the account secret (HKDF, info `ghostdesk-ble-v1`) over the hour since 1970; without an account, random and
new every hour. So own devices know each other, and strangers cannot follow anybody. Name and id are told only inside TLS.

**B2 — Connection.** L2CAP stream, security low, receive size 4096. TLS as on port 7445, then the first message as today. The caller connects when
the hint of this hour or of the one before or after matches, or when the owner has the device list open and flag 2 is set.

**B3 — What runs over Bluetooth.**

| Service | Bluetooth alone | Needs the Wi-Fi path |
|---|---|---|
| Pairing, friends, chat, remote, trackpad, typing, gamepad | yes | |
| Walkie-talkie | yes, Opus only | PCM: refused with `slow` |
| Files | up to 1 MiB together | larger |
| Shared folders | lists | opening, downloading, uploading |
| Speaker, microphone, webcam, casting, screen | | yes |

**B4 — Wi-Fi path.** Service `link`, own devices and friends. Asker: `{"op":"wifi","can":["host","join"]}`. Answer:
`{"role":"host","ssid","pass","port"}` when the asked device opens the network, or `{"role":"join"}`, after which the asker sends
`{"t":"net","ssid","pass","port"}`. Order: a computer hosts before a phone; between two computers the one without Wi-Fi in use. `ssid` is
`GhostDesk-` and 4 characters, `pass` 16 random characters. `{"t":"up"}` once the TLS connection to port 7445 stands and shows the same id;
`{"t":"fail","why"}` with `busy`, `denied`, `radio` or `timeout` (30 s). The network ends 60 s after its last transfer, folder or
screen, or with the `link` channel.

**B5 — Losing the own Wi-Fi.** A computer with one Wi-Fi card leaves its network while it hosts. Is it in use, the owner is asked: "To reach <name>, this
computer leaves its Wi-Fi for a while." A wired computer, or one without Wi-Fi in use, is not asked.

**B6 — Routes.** `lan`, then `direct` (the network of B4), then `tailscale`, then `bluetooth`. The device card says which one: "Bluetooth" or "Direct Wi-Fi".

## Slices

- [ ] N1 — Proof: TLS over a Bluetooth channel
- [ ] N2 — Routes that are not an address
- [ ] N3 — Bluetooth on Linux
- [ ] N4 — Bluetooth on Android
- [ ] N5 — Services over Bluetooth
- [ ] N6 — Wi-Fi path on Linux
- [ ] N7 — Wi-Fi path on Android
- [ ] N8 — Screens and words
- [ ] N9 — Catalog, site, test with devices

### N1 — Proof: TLS over a Bluetooth channel

- **Files:** `android/.../nearby/StreamSocket.kt` (create: a `java.net.Socket` over two streams), `StreamSocketTest.kt` in `androidTest` and in `sharedTest`; `.blocks/ble-echo.py` (create: Linux side, one L2CAP server that passes bytes to a local port).
- **Steps:** 1. `StreamSocket`: `getInputStream`, `getOutputStream`, `close`, `isConnected`, `setSoTimeout` kept but without effect; time limits come from `NearbyWatchdog`, which closes it. 2. `SSLSocketFactory.createSocket(socket, host, port, true)` with the context of `NearbyIdentity`, as client and as server, over two pipes. 3. The same between the Pixel 5 and this computer; measure the bytes per second both ways and the time from tap to the first message.
- **Pass:** both ends see the other's key; 1 MiB arrives unchanged; at least 40 kB/s.
- **If TLS refuses such a socket:** `SSLEngine` with a small loop takes its place behind the same class; no other slice changes. Below 40 kB/s the limit for files in B3 falls to 256 KiB.
- **Not here:** discovery, the app's screens.

### N2 — Routes that are not an address

- **Files:** `linux/src/nearby/tr_nearby.h`, `tr_nearby_devices.c`, `tr_nearby_guard.c/.h`, `tr_nearby_tls.c/.h`, `linux/tests/test_nearby_routes.c`; `NearbyDiscovery.kt` (`NearbyRoute`), `NearbyTailnet.kt` (`mergeDevices`), `NearbyGuard.kt`, `NearbyTailnetTest.kt`.
- **Steps:** 1. A route gets `kind`: `LAN`, `DIRECT`, `TAILNET`, `BLUETOOTH`; order as in B6. A Bluetooth route holds the 6-byte address, its type and the channel number. 2. The guard keeps its 32-bit key: a Bluetooth peer gets `0xF0000000 | (hash of its address & 0x0FFFFFFF)`, a range that no network uses. These keys never reach `connect` or `inet_ntop`; a function `tr_nearby_key_is_bluetooth` guards that. 3. As phones change their Bluetooth address, there is one more limit for all strangers together: 10 strikes in 10 minutes close Bluetooth to unpaired devices for 10 minutes. 4. `tr_nearby_dial(route)` picks `tr_nearby_tcp_connect` or the Bluetooth one, which returns "unreachable" until N3. 5. Access to the screen is refused with `unavailable` over Bluetooth, since grants are bound to an address.
- **Pass:** all nearby tests of both systems as before; new cases for the order, the range and the common limit.

### N3 — Bluetooth on Linux

- **Files:** `linux/src/nearby/tr_ble.h`, `tr_ble_l2cap.c`, `tr_ble_bluez.c`, `tr_ble_hint.c` (create); `tr_nearby.c`, `tr_nearby_receive.c`, `linux/CMakeLists.txt`; `linux/tests/test_ble.c`.
- **Steps:** 1. L2CAP by the kernel's own numbers, without new packages: `AF_BLUETOOTH` 31, `BTPROTO_L2CAP` 0, `sockaddr_l2` written out, `SOCK_STREAM`, `BT_SECURITY` low, `BT_RCVMTU` 4096; bound to number 0, the kernel gives one from 0x80 on. 2. BlueZ through `sd-bus`, which is in use already: `LEAdvertisingManager1.RegisterAdvertisement` with `Type` `peripheral` and `ServiceData`; `Adapter1.SetDiscoveryFilter` with `Transport` `le`, then `StartDiscovery`; devices from `InterfacesAdded` and `PropertiesChanged`. 3. Incoming channels go to the same function as port 7445 after the guard. 4. Bluetooth that is off stays off: the state says `off`, and the page offers "Turn on Bluetooth". (It is off on this computer now.) 5. Advertise while nearby sharing is on and `who` is not `nobody`; search only while the page or panel is open, or for 20 s when something waits to be sent. 6. The hint of B1, new every hour.
- **Pass:** `test_ble` with a BlueZ made by the test on a private bus: advertisement bytes, hints an hour apart, a device seen and gone, adapter off and back. The headless build has it too; without BlueZ everything else works as before.

### N4 — Bluetooth on Android

- **Files:** `BleLink.kt`, `BleFinder.kt`, `BleHint.kt` in `android/.../nearby/` (create); `NearbyHub.kt`, `NearbyNeeds.kt`, `NearbyListener.kt`, `AndroidManifest.xml`; `BleHintTest.kt`.
- **Steps:** 1. Android 10 and newer; older ones show nothing of it. 2. `listenUsingInsecureL2capChannel()`, its `psm` into the advertisement; `createInsecureL2capChannel(psm)` to call; both through `StreamSocket`. 3. Permissions `BLUETOOTH_SCAN` with `neverForLocation`, `BLUETOOTH_CONNECT`, `BLUETOOTH_ADVERTISE`, asked when the owner taps "Find devices without Wi-Fi"; before Android 12 the location permission, with the sentence why Android wants it. 4. `ADVERTISE_MODE_LOW_POWER` in the background, balanced with the app open; search only with the app open, or 20 s for something that waits. 5. The Bluetooth controller of 2.0.0 uses the same radio: while it is connected, there is no search, only advertising. 6. The fixtures for hints are shared with `test_ble.c`.
- **Pass:** unit tests, both builds; on the phone: found by this computer within 10 s with the screen on.

### N5 — Services over Bluetooth

- **Files:** `tr_nearby_service.c`, `tr_nearby_send.c`, `gd_walkie.c`, `gd_share.c`, `gd_av.c`, `gd_cast.c`; `NearbyServices.kt`, `NearbyTransfer.kt`, `WalkieService.kt`; `test_nearby_service_wire.c`, `NearbyServiceWireTest.kt`.
- **Steps:** 1. A service names what it needs: `ANY` or `FAST` (B3). Asking for a `FAST` one over Bluetooth starts B4 first, and only then opens the channel; asked over Bluetooth it refuses with `slow`. 2. Files: up to 1 MiB together at once, above that B4. 3. The queue of a Bluetooth channel holds 64 KiB instead of 4 MiB, so that a chat message does not wait behind a file; files go in blocks of 4 KiB. 4. The walkie-talkie takes no member without Opus over Bluetooth. 5. One Bluetooth channel for each device and service, at most 4 devices at once.
- **Pass:** the table of B3 as a test on both systems, with a slow stream in place of Bluetooth (60 kB/s): a chat message during a file arrives within 500 ms.

### N6 — Wi-Fi path on Linux

- **Files:** `linux/src/services/gd_link.c/.h`, `linux/src/util/gd_hotspot.c/.h` (create); `gd_services.c`, `tr_nearby_guard.c`, `linux/CMakeLists.txt`; `linux/tests/test_hotspot.c`, `test_link.c`.
- **Steps:** 1. `gd_hotspot_open`: the first Wi-Fi device from `nmcli -t -f DEVICE,TYPE device` with `WIFI-PROPERTIES.AP` yes; profile `GhostDesk-Direct`: mode `ap`, `ipv4.method shared`, `ipv6.method disabled`, `autoconnect no`, WPA2, 5 GHz (`band a`), on failure 2.4 GHz once. The address comes from `nmcli -g IP4.ADDRESS`. 2. `gd_hotspot_join`: profile `GhostDesk-Join` with `802-11-wireless.hidden yes`, two tries. 3. Closing deletes the profile and brings back the connection that ran before, whose name is in `link-restore.json`; after a crash the next start does the same. The password goes in by a file descriptor (`passwd-file`), never in the arguments, and never into a log. 4. `gd_link`: B4 and B5 with their time limits. 5. The listener of port 7445 also takes the hotspot's network. The guest may then also use this computer's internet, if it has any, as NetworkManager's `shared` always allows; only own devices and friends get the password, and it is new each time. 6. Route `direct` appears once the same id answered there.
- **Pass:** `test_hotspot` with a script in place of `nmcli`: arguments, order, restore after a crash, no password in any argument; `test_link` with all four failures.

### N7 — Wi-Fi path on Android

- **Files:** `LinkService.kt`, `LinkNetwork.kt` (create); `NearbyHub.kt`, `ViewerActivity.kt`, `FileTransferService.kt`, `AndroidManifest.xml`; `LinkTest.kt`.
- **Steps:** 1. Joining: `WifiNetworkSpecifier` with name and password; Android shows its own window, once for each network. 2. Sockets of this route are opened with `network.socketFactory`; mobile data stays the way to the internet. 3. The viewer is a web page and cannot choose: `bindProcessToNetwork` while it is open on a `direct` route, undone in `onDestroy` and when the network goes. 4. Hosting, for phone to phone or a computer without a fitting card: `startLocalOnlyHotspot`; name and password come from Android; permission `NEARBY_WIFI_DEVICES`, before Android 13 location. 5. The network is held by the running foreground service and given back 60 s after the last use.
- **Pass:** unit tests of the steps with a test network, both builds.

### N8 — Screens and words

- **Files:** `HubScreen.kt`, `DeviceCard.kt`, `SettingsSheet.kt`; `web/hub/hub.js`, `hub.css`, `web/i18n/*.json`; `tr_panel_rows_view.c`; `HubDevicesTest.kt`, `tests/hub.test.mjs`.
- **Steps:** 1. Each card says its way: "Bluetooth", "Direct Wi-Fi", nothing for a LAN. 2. "Find devices without Wi-Fi" on an empty list, with the ghost `SEARCHING`; next to it what is missing: Bluetooth off, permission, Android too old. 3. While the fast path opens: "Opening a direct connection to <name>…" with "Cancel"; every reason of B4 as a sentence. 4. The question of B5. 5. A switch "Use Bluetooth when there is no network", on for own devices, off until the owner agreed once.
- **Pass:** tests, `hub-shots`, `panel-shots` and `android-shots` without overflow.

### N9 — Catalog, site, test with devices

- **Files:** as slice 55 of 2.0.0, plus `icm/docs/nearby-services.md` with B1 to B6.
- **With devices, at the end:** airplane mode with only Bluetooth on: pair, chat, remote, walkie-talkie, a 200 kB picture. Then a 500 MB file: the direct network opens, the speed is noted, and the computer is back in its Wi-Fi within 15 s. The screen over the direct network. Phone to phone. Bluetooth out of reach in the middle. A crash while hosting: the next start restores the Wi-Fi.

## Risks

- Bluetooth cards and phones differ much. Each part can be missing, and the app then says so and works as before.
- A phone in the pocket advertises. The hint changes every hour, and no name is sent.
- Android's window for joining a network cannot be avoided; the text before it explains it.
- Many cards cannot host and stay in a Wi-Fi at the same time (B5).
