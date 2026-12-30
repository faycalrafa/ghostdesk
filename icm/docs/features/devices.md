# Features: finding and using devices

Part of the [feature catalog](../features.md), which holds the summary table.

### Nearby Devices & Direct Sharing

- **Area / Module:** `linux/`, `android/`
- **Purpose:** One list of your computers and phones and those around you: send files to any of them, control computers and reach the services listed below, without a cable or a cloud service.
- **Finding devices:** The panel and the app list other devices by name, type and device code. They appear and disappear by themselves. A device reachable in both ways is listed once. A device is looked for on every network the computer or phone is on, own hotspots included: by mDNS, by a small beacon (UDP 7445) and by a search of each own /24, so it is found also when the router drops multicast. A device on the network of the router above (192.168.1.x seen from 192.168.0.x) is found from the inner side; both then list each other and talk through that one connection (`Through <name>` when a third device passes it on). Two routers with the same private range cannot be told apart. `Scan nearby` and `ghostdesk nearby scan` run every way at once; the command prints each way, the networks tried and how many answered. On a computer `"nearbyOuter": false` in the settings file switches the outer search off.
- **Over Tailscale:** Works away from home, and on Wi-Fi that keeps devices apart. Files use the local network when it works, and Tailscale otherwise; `Tailscale` after the code marks a device reached only that way. A computer asks the online computers and phones of its Tailscale network who they are: about every 10 s while someone looks at the panel or runs `ghostdesk nearby`, otherwise every minute for computers and every 5 minutes for phones, to spare their battery. Android gives apps no list of Tailscale devices, so a phone asks its saved computers that have a Tailscale address, and lists other devices once they contact it.
- **One list:** Each device appears once, with what can be done with it. Your own devices come first as `My devices`, then one group per username of other people, then `Other devices`; the Android app also shows saved computers that are none of these. A computer added by link and the same computer found nearby are one card.
- **Other people's devices:** A Tailscale network can hold devices of several people. They are found like any other, see this device's name, username and code, and can ask. Being on the same network or using the same username gives no trust.
- **Sending:** Drop files on a device in the panel, use Android's Share menu or the app's list, or run `ghostdesk send --to <name or code> <file>...`. Whatever another app shares, text too, is sent only after a tap on its target, also with a single saved computer; the dialog names up to three files. Links to files that are not another app's are refused.
- **From the file manager (Linux):** Right-click files and choose a device under `Send to Lightsout` in Dolphin; in GNOME Files and Nemo it is inside `Scripts`, under the folder `Send to GhostDesk`. Every entry ends with the whole device code, since anyone can choose any name. The host keeps the list current, at most every 10 s while it keeps changing, and removes it when it stops. A file of your own under the menu's name is never replaced or removed, and a second host of the same user leaves the menu to the first one while that runs. `No devices found` opens the panel. The menu runs `ghostdesk send --notify`, which shows a notification when a send cannot start, for example because the device is gone or a folder was chosen; the host reports how a started one ends.
- **Username and passkey:** Asked once on the first start (`Later` skips it), changed or removed in the settings or with `ghostdesk account`. A username has 2 to 32 characters, a passkey 8 to 64; easy ones are refused. The passkey is never sent or stored.
- **Nearby pairing:** Devices with the same username and passkey pair by themselves, on one network or over Tailscale, without a code or a tap; a notification names the new device and offers `Remove`. A removed device stays away until `Pair again`. Changing or removing the account unpairs all devices. A device with your username and another passkey is marked as such. Any device that uses your username without being paired is marked as not one of your devices, in the list and in what it asks.
- **Guessing:** Each attempt over the network tests one guess. Five wrong passkeys in ten minutes, over all devices, pause automatic pairing for ten minutes, and each further pause within a day is twice as long, up to 24 hours.
- **What pairing allows:** Files from a paired device start without asking, and it can control your computer without asking: screen, mouse, keyboard and what the viewer offers. It also counts as your own device for the services of Friends, Chat, Remote Control and the entries after them. Anyone who knows your username and passkey has that. Removing a device or changing the account ends it at once.
- **Ask to connect:** For another person's computer, `Ask to connect` (panel, app, or `ghostdesk connect <name or code>`) shows its owner who asks, with `Allow` and `Refuse`; 60 s without an answer is a refusal. Allowed, the viewer opens. The access ends when the owner disconnects, after two minutes without a viewer, or after 12 hours. The Android viewer then gives the computer nothing from the phone's clipboard and does not save its address. A phone's screen cannot be viewed; see Remote Control for its keys and pointer.
- **Receiving:** For a device that is not paired, a prompt says `<username> · <device> wants to send 3 files`, with the device code, the total size and the file names, and warns if it uses your username. Nothing is transferred before Accept, and 60 s without an answer is a refusal. Both sides see progress and can cancel. Files go to Downloads and never replace or open anything.
- **In the background:** A computer receives whenever the Lightsout host runs, with the panel closed too; `ghostdesk nearby` lists devices and `ghostdesk nearby accept|refuse <transfer>` answers without a screen. A phone receives while the app is open, or always with `Receive in the background`, which shows a small permanent notification. `Settings › Notifications` shows what Android still holds back (notifications, ringing on the locked screen, reaching the phone while it sleeps) with the way to each; a card above the chats leads there. There is no push service.
- **Who can reach this device:** `Everyone nearby`, `Paired devices only` or `Nobody`, in the panel, the app or with `ghostdesk nearby who everyone|paired|nobody`. The setting from 1.8 is kept. A change also ends a pairing in progress that another device started and that it no longer allows. With `Paired devices only`, others can neither ask to send nor to control nor to pair, and get no name when they ask who this is; the announcement on the local network still shows it. With `Nobody` the device is hidden: it is not announced and its port is closed. It still finds others; over Tailscale it asks them with a key made for that one question, so its device code is not shown. They do see its Tailscale address.
- **Safety:** Transfers are encrypted, and each device has its own lasting key. A name proves nothing, since anyone can choose any name: only a device code that matches the one on the other person's screen shows who is asking. Usernames are claims too. The panel, the app and `ghostdesk nearby` show this device's own code. A run in a name that looks like a device code is shown as `…`; a rough imitation, such as `O` for `0`, stays visible, but the real code is always shown with the word "Code". On Android, Accept, the settings buttons and the choice of a target do nothing for 0.7 s after they appear, or while another app covers the dialog. Accepting files never gives access to the screen, input or clipboard. A weak passkey now opens more than files: choose a long one. A computer accepts a connection from a Tailscale address only when it arrives through the network interface that holds its own Tailscale address, so a neighbour on Wi-Fi cannot use such an address. A Tailscale address that works is replaced only after it failed to answer once, so a device that passes connections on cannot put itself in between; what it would pass on stays encrypted for the real device. Repeated refused requests are blocked for ten minutes; a paired device is never blocked by its address. Of the eight connections at a time, at most three per address, the oldest one that has not said anything yet gives way to a new one, so silent strangers do not keep others out.
- **Firewall:** A firewall on the computer must allow TCP and UDP 7445 and UDP 5353 from the local network, and TCP 7445 from Tailscale. The access rules of the Tailscale network must allow port 7445 too, or the device does not appear. Lightsout cannot tell when one blocks them. If 7445 is already in use, another free port is taken; other devices then cannot find this one by asking over Tailscale, which always uses 7445.
- **Limits:**
  - Linux and Android only, on the same Wi-Fi, wired or Tailscale network, or nearby over Bluetooth (see Devices Without a Shared Network). Not over other VPNs; over the open Internet only with `Reach me over the internet` (see Over the Internet). Guest networks that keep devices apart need Tailscale on both.
  - Over Tailscale both devices need 1.8.0. Phones do not find other phones there. IPv6-only networks and Tailscale without a network interface (userspace mode) are not supported. A phone knows Tailscale by its two addresses, IPv4 and IPv6, so with IPv6 turned off in Tailscale it does not use it for sharing.
  - When Tailscale can connect two devices only through its relay, transfers work but are slower.
  - The file manager menu takes files, not folders or links. After a crash of the host it shows the last devices until the next start.
  - Files only, 256 per request. No folders. An interrupted transfer goes on where it stopped when both devices have 3.6.0 (see Transfers); with an older one it starts again.
  - Automatic pairing needs 1.10.0 on both devices; pairings made with 1.9 end. With an older one, sending with Accept still works. At most 64 paired devices.
  - Tailscale still lets your whole tailnet open this computer without asking.
  - With `Paired devices only`, this device's name stays visible on the local network, because paired devices find it that way. A computer's separate announcement for remote control carries its name too.
  - Someone on the network with several addresses can cause the pause of automatic pairing, up to 24 hours.
  - A passkey with a character that Unicode writes in two ways, such as `Ω` (Ohm sign), may not match between a computer and a phone. The phone's passkey arithmetic does not take a constant time; measuring it over a network is not practical at this size.
  - A paired device keeps the name it was stored under until it is removed and paired again.
  - Linux refuses a passkey with separately typed accents, and does not detect other text that Android would write differently, in some non-Latin scripts. If such a passkey fails, choose another.
  - Secrets are wiped from memory only as far as possible: not in Android's strings and numbers, nor in the receive buffer of the Linux host's local web server. Android's arithmetic does not promise constant time.
  - Before Android 12, `Accept` in the notification only opens the app.
  - A transfer slower than about 0.5 KB/s can fail.
  - Someone on the network can fill the list with false devices under any name, or hold a real device's place in it. A file goes only to the device with the listed code, so compare the code before sending to a new one.
  - Protection from other apps drawing over the Android dialogs was tested with simulated touches only.
  - A phone acting as a hotspot cannot receive from the devices connected to it.
  - While the phone's viewer is open, the phone is hidden unless `Receive in the background` is on.
  - Not available on a host started with `up --direct`.
- **Tested:** Two Linux hosts, and the Android code against a Linux host, in an isolated network on one computer: automatic pairing, direct files, access, removal and refusals; the Android screens on an emulator. The account, pairing by itself and control were not tried between real devices. Earlier versions were tried between a Pixel 5 and a KDE computer (not this version): on 2026-12-24 (v1.7.1) on one Wi-Fi and on 2026-12-25 over Tailscale, files both ways, unchanged. The menu was checked in the real Dolphin 26.12; GNOME Files and Nemo only through their script files.
- **Entry points:** Panel list, drop and account sheets, file manager menu `Send to Lightsout`, the app's Hub, first-start screen and settings, Android Share menu, notifications, `ghostdesk account`, `ghostdesk connect`, `ghostdesk nearby`, `ghostdesk send`, `/api/nearby*` (local only).
- **Owning files:** `linux/src/nearby/`, `linux/src/mdns/tr_mdns_browse.c`, `linux/src/host/tr_host_{nearby*,access,grants}.c`, `linux/src/cli_{nearby*,account}.c`, `android/app/src/main/java/com/ghostdesk/android/{nearby,ui/hub,ui/account,ui/nearby,ui/share}/`.
- **This version:** the search of every network, the outer router and `reach` were tested with automated tests and hosts in isolated networks on one computer (`reach-e2e`: two routers, no multicast, two interfaces); not yet between real devices.
- **Status:** `beta`. Next steps: [`nearby-sharing-draft.md`](../nearby-sharing-draft.md).

### Devices Without a Shared Network

- **Area / Module:** `linux/`, `android/`, `web/`
- **Purpose:** Two devices with no common Wi-Fi and no Tailscale still find each other and work together.
- **Over Bluetooth alone:** Pairing, friends, chat, remote control with gamepad, walkie-talkie (Opus), files up to 1 MiB together and listing shared folders. A device reached this way is marked `Bluetooth`.
- **Direct Wi-Fi:** Larger files, folder transfers and changes, speaker, microphone, webcam, casting and the screen make one side open a temporary Wi-Fi network (`Direct Wi-Fi` on the card). A computer hosts before a phone; a computer that would leave the Wi-Fi it uses asks first. A banner shows progress with `Cancel`; the network ends 60 s after its last use and the earlier Wi-Fi returns, also after a crash.
- **Switches:** Android: `Find devices without Wi-Fi` (shown even when Tailscale computers are listed, hidden once BLE is ready with discovered devices) and a setting, off until agreed; it asks for nearby-devices and Wi-Fi (or location) permissions and Bluetooth. Foreground scanning uses software filtering (`SCAN_MODE_LOW_LATENCY`, `MATCH_MODE_AGGRESSIVE`), cached `BluetoothDevice` + `ADDRESS_TYPE_RANDOM` fallback on API 33+, 10 s retry, and rotated RPA eviction; LAN/hotspot discovery uses `localInterfaceSubnets`, `MulticastLock`, debounced `NetworkCallback` restarts, and API 34+ `onServiceLost` re-watch. Linux: desktop app Bluetooth switch; Lightsout never powers an adapter by itself.
- **Limits:** Android 10 or newer; BlueZ on Linux, NetworkManager for the direct network. Windows has neither. Protocol in [`nearby-services.md`](../nearby-services.md), B1 to B6. On Linux, version 3.3 and older can crash the kernel's Bluetooth stack (unbound L2CAP sockets enter ERTM mode on LE links), and a restart is needed once to recover `bluetoothd`. Version 3.4 binds sockets to an LE address and refuses to write unless `BT_MODE` is 3, keeps BlueZ calls non-blocking with backoff, omits `ServiceUUIDs` from the 31-byte advertisement, and bounds host stop with a 10 s watchdog and `TimeoutStopSec=20`.
- **Tested:** Automated tests (`test_ble`, `test_stop_watch`, `test_bt_services`, `test_hotspot`, `test_link`, `BleHintTest`, `BtServicesTest`, `LinkTest`, `NearbyDiscoverySubnetsTest`) and `SIGTERM` stop test (`0.30 s` on port 17591); real-device checks for 2.1.0 done. Real Bluetooth adapter post-reboot (`journalctl -k -b | grep -c 'kernel BUG'` = `0`) is not tested yet.
- **Entry points:** Device lists, the app's Hub and Settings, `/api/hub/link/{cancel,bluetooth,bluetooth-on}`, the service `link`.
- **Owning files:** `linux/src/nearby/tr_ble*`, `tr_nearby_direct.*`, `linux/src/services/gd_link*`, `linux/src/util/gd_hotspot.*`, `android/.../nearby/{Ble*,Link*,NearbyDiscovery}.kt`, `android/.../ui/nearby/{BluetoothFind,LinkBanner}.kt`, `desktop/src/shared/hub/link-model.js`.
- **Status:** `beta`.

### Remote Control

- **Area / Module:** `linux/`, `android/`, `web/`
- **Purpose:** Use one device as a remote control, trackpad, keyboard or gamepad for another without streaming its screen.
- **Controls:** The keyboard page has a trackpad, mouse buttons, Esc, Tab, arrows, F keys and Ctrl, Alt, Shift and Super that hold for the next key. The gamepad is the viewer's own (`web/pad/`), with its presets and layout editor.
- **Targets:** A Linux computer needs access to `/dev/uinput`. An Android phone takes media and volume keys; pointer, navigation and typing need its accessibility service, which the owner turns on. A notification there has `Stop`.
- **In a call:** A side that says yes to `control` can be pointed at and typed to on its shared screen (see Calls); on an own device the same starts from the device page.
- **Own phone:** `Control` on its row opens it without a touch there when its accessibility service is on, `My devices need no yes` is on (default) and it is unlocked; a notification with `Stop` stays up. Without the app operation `PROJECT_MEDIA` the picture is a series of still pictures, and the notification offers smooth video.
- **Limits:** Own devices and friends only. Held keys are released 1 s after the sender stops repeating them.
- **Tested:** Automated tests of packets, permissions and pages (`test_remote_wire`, `RemoteWireTest`, `RemoteTargetTest`, `tests/hub-remote.test.mjs`); pointing and control in a call were not run with a real uinput device or a gesture on a phone.
- **Entry points:** `Remote` in the local hub page and the Android app.
- **Owning files:** `linux/src/services/gd_remote*.c`, `linux/src/input/tr_uinput_remote.c`, `desktop/src/shared/hub/remote-*.js`, `android/.../remote/`, `android/.../ui/remote/`.
- **Status:** `beta`

### Bluetooth Controller

- **Area / Module:** `android/`
- **Purpose:** Use the phone as a standard Bluetooth remote, keyboard, mouse and gamepad for a computer, phone or TV that has no Lightsout.
- **Limits:** Android 9 or newer, and a phone whose maker offers the Bluetooth HID device role. US keyboard layout. Supports `PrintScreen` (`0x46`), all 8 left/right modifier DOM codes (`Control`, `Shift`, `Alt`, `Meta`), and zero-usage report filtering. Registered only while its screen is on view.
- **Tested:** Report and key layout by unit tests (`HidReportsTest`); not tried on real devices yet.
- **Entry points:** The Bluetooth pane of the Android remote screen.
- **Owning files:** `android/.../remote/{BluetoothRemote,HidReports,HidKeymap}.kt`, `android/.../ui/remote/BluetoothPane.kt`.
- **Status:** `beta`

### Connection Details

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** The owner sees how each device is reached, and is not offered what cannot work.
- **What it shows:** The way in words, both addresses, who passes the connection on, how long an answer takes, since when, the other known ways, the server and relay in use (UDP or port 443), this month's use of an own server (desktop), and how the sound and pictures of a running live screen or call go. For a device that is away: why, and how messages go. `Copy` puts it into the clipboard; nothing is logged or sent.
- **Dimmed actions:** An action that cannot work now stays in its place and says why on a tap: away, no relay, the month used up, only Bluetooth, no Accessibility on the phone, a screen shared already. `See live` works without Accessibility.
- **Limits:** The other device answers what it can do (contract R26) to own devices and friends only, at most once a minute. One before 3.6.0 does not answer: then nothing is dimmed for that reason. The Android page does not show this month's use of an own server.
- **Tested:** `test_can`, `CanTest`, `BlockedTest`, `desktop/test/connection.test.tsx`, `MainScreensTest`. Not tried between real devices over a relay.
- **Entry points:** Long press on a device or friend, `Connection` in the three dots, right click in the desktop list, `Info` in a chat.
- **Owning files:** `linux/src/services/gd_{can,ways}.c`, `android/.../nearby/{CanService,NearbyWays}.kt`, `android/.../ui/hub/{Connection*,Blocked}.kt`, `desktop/src/ui/devices/{Connection.tsx,connectionModel.ts,blocked.ts}`.
- **Status:** `beta`

### Transfers

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** Large files survive a lost connection, a pause and a restart, and all of them stand in one list.
- **How:** Chat downloads and `Send files` can be paused by either side, go on by themselves after a cut (2 to 60 s) and keep their part for 7 days without progress (contract R27). A file that changed meanwhile ends the transfer and says so. The list holds 200 entries on each device alone: running, waiting, paused and past, with speed, time left and the actions that apply.
- **Limits:** `Send files` goes on only between two devices with 3.6.0, and not over Bluetooth. Folder transfers show speed and can be cancelled, not paused; a download can be started again from the list, an upload has to be chosen again. On Android a file from an app that gives no lasting permission has to be chosen again after a restart. A sender that cancels leaves the receiver waiting until its owner cancels there or a week has passed.
- **Tested:** `test_nearby_resume`, `test_nearby_parts`, `test_transfer_log`, `test_chat_media`, `NearbyPartsTest`, `TransferLogTest`, `ChatMediaTest`, `desktop/test/transfers.test.tsx`; `fetch-e2e` (`restart`, `pause`, `send`, `old` with a 3.5.0 host). `nearby-e2e --android` (the Android code cut and going on against a Linux host). Not tried on a real phone, or with one that was restarted.
- **Entry points:** `Transfers` in the bar of Devices on both apps, the notification of a running transfer, the buttons on a file in a chat, `ghostdesk nearby`, `ghostdesk nearby pause|resume <transfer>`.
- **Owning files:** `linux/src/nearby/tr_nearby_{outbox,parts,resume,transfers}.c`, `linux/src/services/gd_{transfer_log,chat_fetch*}.c`, `android/.../nearby/{NearbyOutbox,NearbyParts,NearbySends}.kt`, `android/.../transfers/`, `android/.../ui/transfers/`, `desktop/src/ui/transfers/`.
- **Status:** `beta`

### Shared Folders

- **Area / Module:** `linux/`, `android/`, `web/`
- **Purpose:** Let chosen devices browse a folder of yours and fetch files, without sending them one by one.
- **On the phone:** `My files` shows the phone's folders and cards, opens and sends files and shares a folder from where it is. It needs Android's `All files access`, asked for only there; sharing with `Choose a folder` works without. `Shared with me` lists only devices and friends that share something, also on the computer; one that is away stays, dimmed.
- **Levels:** `Download only`, `Download and upload` or `Full`, with a list of ticked devices for each folder. Taking a share away stops a transfer or deletion within 1 s.
- **Limits:** Own devices and friends. Home, settings, key folders and system folders can never be shared on Linux; links are not followed. One transfer at a time on each connection. Nothing can be renamed or deleted in `My files`; private folders of apps are never shown or shared.
- **Tested:** Automated tests (`test_share`, `test_share_fs`, `FolderTest`, `LocalFilesTest`, `tests/hub-folders.test.mjs`); not tried on real devices yet.
- **Entry points:** `Folders` in the Android app and the desktop app, `Shared folders` in the local hub page.
- **Owning files:** `linux/src/services/gd_share*.c`, `desktop/src/shared/hub/folders-model.js`, `android/.../folders/`, `android/.../ui/folders/`.
- **Status:** `beta`

### Speaker Microphone and Webcam

- **Area / Module:** `linux/`, `android/`, `web/`
- **Purpose:** Play a computer's sound on another device, and use a phone's microphone or camera in apps on a Linux computer.
- **Limits:** A speaker is let in at once on own devices and asks for friends; microphone and webcam need a touch on the phone every time, and a notification with `Stop` stays while they run. The webcam needs `v4l2loopback` or a PipeWire camera. The Android app has no way to use another device's microphone or camera.
- **Tested:** Automated tests with faked sound and camera (`test_av`, `AvTest`, `tests/hub-av.test.mjs`); not tried on real devices yet.
- **Entry points:** `Sound & camera` in the local hub page; the Android app's sound and camera screen and requests.
- **Owning files:** `linux/src/services/gd_av*.c`, `gd_vcam.c`, `desktop/src/shared/hub/av-model.js`, `android/.../av/`, `android/.../ui/av/`.
- **Status:** `beta`

### View Screen

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** See what is on another device's screen right now, as one PNG at its full pixel size, without opening a live view.
- **Limits:** Own devices are let in, a friend is asked every time, strangers are refused. Not over Bluetooth. A phone needs Android 11 and Lightsout's accessibility service; a computer needs a saved screen permission and `libpng16`. A locked device gives none, protected windows stay black, and a friend never gets a picture of Lightsout on a phone. At most 32 MiB and 15 s. The owner sees a notification after each picture. It stays in memory unless saved or shared. Both devices need 2.3.0.
- **Tested:** `test_png`, `test_host_still`, `test_screen`, `ScreenServiceTest`, `desktop/test/picture.test.tsx`; `ScreenPictureTest` on an emulator; a Pixel 5 took a picture of a KDE computer.
- **Entry points:** `View screen` in the device menu of the Android app and the desktop app.
- **Owning files:** `linux/src/services/gd_screen*.c`, `linux/src/host/tr_host_still.c`, `linux/src/util/gd_png.c`, `android/.../screen/`, `android/.../ui/screen/`, `desktop/src/ui/screen/`.
- **Status:** `beta`


### QR Pairing

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** Become friends, or put a phone into your own account, by showing a code instead of typing.
- **What it does:** `Add a friend` shows a code; scanning it sends a friend request that is accepted without a further question. `Add my own device` on a signed-in device puts the scanning phone into the same account without typing the passkey. The phone scans and shows; the computer only shows.
- **Without a camera:** A code can be read from a picture, from the clipboard or as pasted text, on the phone also from the gallery and the Share menu (see One Code).
- **Limits:** A code to add works once and for 5 minutes; five wrong tries within 10 minutes end every shown code. A computer has no camera scanner. Somebody who photographs a code in that time can use it.
- **Tested:** Automated tests (`test_nearby_qr`, `NearbyQrTest`, fixture `tests/fixtures/qr-add.json`) and one desktop screen test; camera scanning between two real devices has not run.
- **Entry points:** Settings and the add menu of the Android app and the desktop app; `lightsout://add` links.
- **Owning files:** `linux/src/nearby/tr_nearby_qr.c`, `desktop/src/ui/settings/AddCode.tsx`, `android/.../nearby/{NearbyQr,NearbyJoin}.kt`, `android/.../ui/qr/`.
- **Status:** `beta`

### Node

- **Area / Module:** `linux/`, `desktop/`, `android/`
- **Purpose:** A computer that stays on keeps messages for people who are away and passes connections on between devices that cannot reach each other.
- **What it does:** `Settings -> Node` has two chores (both off by default): `Keep messages for others` (`ghostdesk node on|off`, storage limit 50, 200 or 1000 MiB) and `Relay connections for others` (`ghostdesk node relay on|off`, running `lightsout-relay` in `MODE=edge`). Both are gated by a 7-item self-test check (`node/check.json`: storage, memory, unmetered connection, master connection, upload speed, relay program, reachable UDP ports); a failing re-check turns a chore off and logs `unfit`. It works with the window closed. It keeps a sealed message for at most **48 hours** (counted when first given), delivers it when the receiver appears, and tells nodes it reaches that the job is done. Since 3.3 a job is placed on at most **3 nodes** with **no copies between nodes**: nodes answer `have` only with what is done, and `get` is ignored. A message is shown once. While a chore is on, `node/traffic` shows live ephemeral traffic (never stored or logged). Phones and computers use the nodes they reach; only a computer is one.
- **What a node sees:** Which devices a waiting message is for and how large it is, not who wrote it or what it says. It cannot mark it done. While relaying, its owner sees live peer addresses and device codes on the open page only.
- **Limits:** **5 MiB** for each writer; from a stranger also 20 jobs, from friends and own devices 200 jobs. A full node refuses and the writer keeps the message. Most home computers pass for messages only, because relaying needs forwarded UDP ports (`3478` and `49160`–`49223`).
- **Tested:** Automated tests (`test_node`, `test_node_wan`, `test_node_check`, `test_edge`, `test_mail`, `MailTest`) with mocked network and fake edge processes. `.blocks/relay-e2e.py` and `.blocks/net-e2e.py` exited `77` on this host because unprivileged user namespaces are blocked. Not tested with a public master, between two real devices, or with a phone.
- **Entry points:** `Settings -> Node` in the desktop app, `ghostdesk node on|off|relay on|off|check|traffic|status|log`, `POST /api/hub/node/{set,clear,log,check,traffic}`.
- **Owning files:** `linux/src/services/gd_node*.c`, `linux/src/util/gd_edge.*`, `linux/src/cli_node.c`, `desktop/src/ui/settings/{Node,NodeCheck,NodeLog,Traffic}.tsx`, `android/.../nearby/NodeService.kt`, `android/.../chat/ChatMail.kt`.
- **Status:** `beta`

### Over the Internet

- **Area / Module:** `shared/reach/`, `linux/`, `android/`, `desktop/`
- **Purpose:** People who share no network find and reach each other by username and device code, with end-to-end encryption and no account with anybody.
- **What it does:** `Reach me over the internet` (on by default since 3.2.0, on phone and computer; it sends nothing before an account exists; turn it off in `Settings -> Over the internet` or with `ghostdesk internet off`; a stored off on a computer stays, a phone is turned on once and shows a card with `Turn off`). `Add by username` finds such a device and sends a friend request; friends found once are reached again without typing. Hosts use master servers from `relay/masters.json` (plus fetched/cached tier 2) to find the closest relays and message nodes (see Relay Network), and fall back to direct connections, a node in reach, the BitTorrent DHT, public STUN servers and up to four of five public Nostr relays (messages up to 45 KiB sealed and call setup).
- **What others learn:** Whoever knows the username and device code can learn the device's internet address. A master server sees addresses, device IDs, and which device leaves a job for which (contents stay sealed). Nostr relays see addresses and times, not contents; DHT nodes see an address and a random-looking number. Nothing here hides who talks to whom.
- **Over a relay (3.5.0, R24, R25):** When two routers let no direct connection through, everything (chat, files, folders, remote, calls, live screens) goes through a relay, and over TCP 443 where UDP is blocked. The connection moves to a direct way by itself when one works, and to another relay when one fails, without starting again. The way is shown as `Through a relay` or `Through a relay (port 443)`.
- **Limits:** Both sides need an account. Without a server that lets you in, routers that allow no direct connection leave messages only. A stream ends after 30 s without any way. Mobile data gives no DHT in the background. A message through Nostr relays is at most 45 KiB sealed; larger ones wait. Relays may refuse or be down.
- **Tested:** Automated tests (`test_net`, `test_dir`, `test_dir_jobs`, `test_masters`, `test_reach_*`, `NetTest`, `NetRelayTest`), and `net-e2e`, `link-e2e` (strict routers, blocked UDP, lost relays, move to direct) in isolated networks on one computer. On the real Internet only the Nostr relays (4 of 5) and a DHT write/read were checked earlier. **Not tested:** no public server, no two real devices, and no phone on mobile data.
- **Entry points:** `Settings -> Over the internet` (desktop, Android), `Add by username`, `ghostdesk internet on|off|status`, `ghostdesk nearby find <username> <code>`, `POST /api/hub/net/{set,find}`.
- **Owning files:** `shared/reach/`, `linux/src/net/`, `linux/src/cli_net.c`, `android/.../reach/Net*.kt`, `android/.../reach/RelayClient.kt`, `desktop/src/ui/settings/{Internet,Directory}.tsx`, `desktop/src/ui/devices/FindPerson.tsx`.
- **Status:** `beta`

### Relay Network

- **Area / Module:** `relay/`, `linux/`, `desktop/`, `shared/`
- **Purpose:** Find relays and message nodes through master servers, closest first, and let suitable computers help.
- **What it does:** Hosts keep a three-tier list of masters (compiled from `relay/masters.json`, cached/fetched from GitHub, and directory-named), prove their device identity over WebSocket, and receive a directory of challenged relays and caching nodes. Nodes are ranked by measured median RTT (STUN binding requests for relays, master-relayed `probe` for caching nodes). Sealed jobs go through a master to the 3 closest caching nodes (48 h, 5 MiB per writer, no copies between nodes); messages up to 45 KiB also go through Nostr for phones. Calls request short-lived TURN credentials for the two closest relays. A computer runs a 7-item check (`disk`, `memory`, `metered`, `master`, `uplink`, `program`, `ports`) before keeping messages or relaying, and shows live ephemeral traffic in `Settings -> Node` and `ghostdesk node traffic`.
- **What a master sees:** The IP address and device ID of every connected client and node, and which device leaves a job for which. Owners of relays see client/peer addresses and device codes only in live memory while the page is open. Contents stay end-to-end encrypted; traffic rows are never stored or logged.
- **Limits:** `relay/masters.json` ships empty until the first master is added; without a master, 3.3.0 works as 3.2 and masters can be added later through GitHub without an update. Most home computers get `Messages only` because relaying requires reachable forwarded UDP ports (`3478` and `49160`–`49223`).
- **Tested:** Automated unit and integration tests across `relay/` (`directory`, `edge`, `challenge`, `jobs`, `cache`), `shared/` (`test_reach_rank`), `linux/` (`test_masters`, `test_dir`, `test_dir_jobs`, `test_edge`, `test_node_check`, `test_node_wan`, `test_node`, `test_call`, `test_mail`), and `desktop/` (settings/directory/check/traffic + screenshots). `.blocks/relay-e2e.py` exited `77` on this host (unprivileged user namespaces blocked). **Not tested:** no public master server, no two real devices, and no real router port forwarding.
- **Entry points:** `Settings -> Over the internet`, `Settings -> Node`, `ghostdesk internet status`, `ghostdesk node relay|check|traffic`.
- **Owning files:** `relay/src/`, `shared/reach/lo_rank.c`, `linux/src/net/gd_{masters*,dir*}`, `linux/src/util/gd_edge.*`, `linux/src/services/gd_node_{check,measure,wan,traffic}.*`, `desktop/src/ui/settings/{Directory,NodeCheck,Node,Traffic}.tsx`.
- **Status:** `beta`

### Your Own Server

- **Area / Module:** `relay/`, `linux/`, `android/`, `desktop/`
- **Purpose:** A relay, mailbox and meeting point that belongs to you and lets in only whom you want.
- **What it does:** `Settings -> Over the internet -> Servers` adds a server by its link (`lightsout://server?...`, pasted or scanned). The first device with the setup code owns it; your other devices and, unless switched off, your friends are let in by themselves. The owner sees this month's traffic of each device, invites others by link or QR code, and removes devices. Friends learn of the server with your card. Phones are full clients: directory, mailbox (large messages too), knocks and relay.
- **Who is let in:** `ACCESS=owner` (default), `invite` or `public`. Whoever is removed loses connections, relay and credentials within 5 s. Limits for each device: 20 Mbit/s, 50 GB a month, 8 relay connections (4, 5 and 4 with `public`); 500 GB and 200 Mbit/s for the server.
- **What it sees:** The internet address and device ID of every connected device; which devices send each other a knock or leave a message; which addresses use the relay, when, for how long and how many bytes; with the owner's list, which devices are yours and which are friends'. Not names, messages, files, screens, sound or what a connection is for. It keeps the list of devices, two months of byte counts and sealed messages for up to 48 hours. Its log has no address, device ID or name.
- **Limits:** The relay is IPv4 only. The program needs a public address and a name; see `relay/DEPLOY.md`. A provider counts about twice the relayed bytes.
- **Tested:** `relay/tests` (access, limits, peers, posts, tunnel), `test_servers`, `test_net_relay`, `test_reach_{turn,ways}`, `MasterHubTest`, `MasterJobsTest`, `ServersTest`, `desktop/test/settings.test.tsx`; `server-e2e` (stranger, limits, private, old versions, silent logs) and `relay/tests/guide.sh` on one computer. **Not tested:** on a public address or with real devices.
- **Entry points:** `Settings -> Over the internet -> Servers`, `ghostdesk server add|list|remove|invite|people`, `POST /api/hub/net/server-*`.
- **Owning files:** `relay/src/{access,limits,posts,tunnel,peer_rules}.rs`, `relay/DEPLOY.md`, `linux/src/net/gd_{servers,login,posts,net_relay}.c`, `shared/reach/lo_{turn,ways}.c`, `android/.../master/`, `desktop/src/ui/settings/Servers.tsx`.
- **Status:** `beta`

### Clipboard to a Device

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** Put what is in this device's clipboard into another own device's, without a viewer or a file.
- **What it does:** A `Paste to clipboard` icon on each own device sends text (up to 256 KB) or a PNG or JPEG picture (up to 12 MB) with the service `clip` (contract R12 in [`reach.md`](../reach.md)). The content is never logged or stored in a file by the protocol.
- **Limits:** Own devices only. No picture over Bluetooth. One at a time for each device. Both sides need 3.2.0.
- **Tested:** `test_clip`, `ClipTest`, `desktop/test/devices.test.tsx`, `nearby-e2e` step `clip` on one computer; not tried between two real devices.
- **Entry points:** A device's row in the desktop app and card in the Android app.
- **Owning files:** `linux/src/services/gd_clip*.c`, `desktop/src/main/clip.ts`, `android/.../clip/`, `android/.../ui/hub/HubClipboard.kt`.
- **Status:** `beta`

### Control Link for a Browser

- **Area / Module:** `android/`, `site/`
- **Purpose:** Get help on a phone from somebody who has nothing installed.
- **What it does:** `Share a control link` makes a link to a page on GitHub Pages (`site/r/`). The owner says yes to each browser, then Android asks to share the screen. The browser sees the screen, taps, types and presses Back, Home and Recents like a friend: nothing on a locked phone or in Lightsout's own windows. One browser at a time; the link ends after 10 minutes unused, or with `Stop`. Contract R15 in [`reach.md`](../reach.md).
- **Limits:** No sound. There is no TURN server, so it fails between two routers that change ports, often on mobile data. Public Nostr relays carry the sealed setup. Control needs the accessibility service. Whoever can change the site's repository could change the page: the yes on the phone is the guard.
- **Tested:** `tests/control-link.test.mjs`, `BrowserLinkTest`, the page in headless Chrome against a fake phone and fake relays; not tried with real relays, a real phone, Firefox or a touch screen.
- **Entry points:** `Settings -> Remote control -> Share a control link` on the phone.
- **Owning files:** `android/.../link/`, `android/.../ui/link/`, `site/r/`.
- **Status:** `beta`

### Self-Hosted Relay Server

- **Area / Module:** `relay/`
- **Purpose:** Optional self-hostable `FROM scratch` Rust micro-server (`fayalrafa/lightsout-relay` 0.3.0; older ones do not belong on a public address) providing WebSocket signaling and master directory, device-proof handshakes, active challenges and eviction, sealed message caching (`CACHE_DIR`), blind STUN/TURN UDP relaying (short-lived HMAC-SHA1 REST credentials), and a fail-closed dark `/admin` dashboard in `MODE=all`.
- **Modes:** `MODE=all` (default: master signaling + STUN/TURN + optional cache + optional `/admin`), `MODE=relay` (blind UDP relay + optional cache + outbound `ws://`/`wss://` heartbeat to `SIGNAL_URL`, no dashboard), `MODE=signal` (control plane only, no dashboard), `MODE=edge` (stdin/stdout JSON STUN/TURN child process launched by the Linux host, no HTTP or master connection).
- **Operator variables & dashboard:** `MASTER_ID`, `OPEN_NODES`, `TRUST_PROXY`, `CHALLENGE_SECS`, `CACHE_DIR`, `CACHE_LIMIT_MB`, `RELAY_PORT_MIN`, `RELAY_PORT_MAX`, `ACCESS`, `SETUP_CODE`, `PUBLIC_URL`, and the limits `DEVICE_*`, `MONTH_GB`, `MAX_MBIT` (`ALLOW_PRIVATE_NODES` and `ALLOW_PRIVATE_PEERS` are test-only). `/admin` shows tiles for `Cached jobs` and `Cache used` and columns for `Capabilities` and `Reliability`.
- **Security:** Blind packet forwarding, fail-closed TURN (`403` without `TURN_SECRET`), fail-closed `/admin` (`404` without `ADMIN_TOKEN` or `ADMIN_USER`+`ADMIN_PASS`), constant-time SHA-256 checks, non-root `USER 10001:10001`, private, loopback, link-local and other reserved peers and ports below 1024 are refused; a log without addresses, IDs or names.
- **Entry points:** `relay/DEPLOY.md` with `docker-compose.yml` and `Caddyfile`, `relay/README.md`, TCP `8080`, UDP `3478`, optional UDP `RELAY_PORT_MIN`–`RELAY_PORT_MAX` (e.g. `49160`–`49223`).
- **Owning files:** `relay/src/`, `relay/Dockerfile`, `relay/tests/`.
- **Status:** `active`
