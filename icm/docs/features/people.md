# Features: people: friends, chat, calls

Part of the [feature catalog](../features.md), which holds the summary table. Protocol: [`reach.md`](../reach.md) and
[`nearby-services.md`](../nearby-services.md).

### Friends

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** Let another person use a few things without giving them your account. The list shows one entry for each person, with their username; their devices are on the person's page only.
- **Adding:** `Add friend` on the card of somebody who is near or on the network of a friend's node; when they asked first the card shows `Accept`. A request also comes as a notification and stays until it is answered (30 days at most). An accepted request makes both people friends on all devices of both. A QR code or `Add by username` also sends a request (see QR Pairing and Over the Internet). Up to 64 friends.
- **What it allows:** Chat and calls; the walkie-talkie when it is on at both ends. Remote control, speaker and casting ask each time. `Let this friend control this computer without asking` on the friend's page opens both ways to control: this computer's screen (`Control`) and the remote without a picture. Switching it off or ending the friendship ends what runs at once; it holds for this computer only and is off at first; microphone and webcam always ask. A shared folder is seen only when the friend is ticked for it. Friendship never accepts files, and the screen is shown only when its owner agrees. A friend's phone can be asked to be seen and controlled from the person's page without a call: nothing is sent before its owner taps `Allow control` and answers Android's question, within 45 s. A friend's computer is asked with `Control`. `Call` is on a friend's row and page on the desktop and on the friend's sheet on the phone.
- **Limits:** Linux and Android. An older version gets the former question for 60 s. The friends file is now version 2, which 3.0.x cannot read; a copy of version 1 is kept. An Android phone controlled by a friend keeps the friend out of Lightsout's own windows.
- **Tested:** Automated tests (`test_nearby_friends`, `test_sync`, `NearbyFriendsTest`, `SyncTest`, `HubDevicesTest`, `desktop/test/devices.test.tsx`, `nearby-e2e --chat` and `--android` on one computer); the new lists and requests were not tried between two real devices.
- **Entry points:** The device list of the desktop app and the Android app, the person's page, notifications, `ghostdesk nearby friends`, `POST /api/hub/friend`.
- **Owning files:** `linux/src/nearby/tr_nearby_friend*`, `tr_person*`, `linux/src/services/gd_friends.c`, `desktop/src/ui/devices/`, `android/.../nearby/NearbyFriend*.kt`, `android/.../ui/hub/`.
- **Status:** `beta`

### Chat

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** Chat with people, not devices, without another service. It is the first tab and start page on phone and desktop (a TV keeps its start screen). One contact and one conversation for each person, whichever device wrote; own devices are never contacts. Somebody nearby without a username is offered under Devices only.
- **What it carries:** Text, emoji, photos (sent as JPEG of at most 1600 px and 1 MB without location data; chosen as a file, the original goes, with a small picture of it), files, and voice messages of at most 5 minutes. Who is written to may answer without a question, on all own devices. A message can be quoted, gets one reaction from each side and can be deleted on the own devices. 1 to 3 emoji alone are shown large; the desktop has an emoji picker. The attach menu also has the requests to control their computer, see their screen and open their shared folders.
- **Where people meet:** The same network, Tailscale, Bluetooth or direct Wi-Fi. A message to somebody who is away can also wait on a node (see Node), and with `Reach me over the internet` on it goes directly or, when that fails, through a server of your own (see Your Own Server) or public Nostr relays.
- **Large files:** Above 1 MB (1 048 576 bytes) a file is an offer, fetched on tap straight from the device that has it while both are on, never over Bluetooth and not kept by a node; since 3.5.0 it also runs over a relay when the devices do not meet directly. Since 3.4.0 (contract R20) downloads resume from the bytes already received (`from`), send per-packet receipts (`0x71`), pace window and packet size to leave room for messages, back off and retry automatically (2, 4, 8, 16, 32, then every 60 s); since 3.6.0 (R27) either side can pause them and the part survives a restart for 7 days, trigger a reach knock every 30 s while the holder is offline, and display speed, paused progress, and `space`/`storage` errors. Over the Internet, the KCP stream paces its send window without halving permanently on loss (`rx_minrto = 300`).
- **Limits:** One to one, up to 4000 characters; the newest 1000 messages with each contact are kept. A first message from somebody else waits for `Accept` or `Block`. A peer with an older version gets text only and stays a contact by device until updated, and gets no node mail.
- **Tested:** Automated tests (`test_chat`, `test_chat_store`, `test_chat_media`, `test_chat_pace`, `test_reach_stream`, `test_mail`, `ChatTest`, `ChatStoreTest`, `ChatMediaTest`, `ChatPaceTest`, `MailTest`, `tests/hub-chat.test.mjs`, `desktop/test/chat.test.tsx`); `fetch-e2e` (Slice 8, offline privileged container, all 8 stories `ok: true`: `lan` `349.53 MB/s`, `slow256k` `71.8 s` max delay `0.8 s`, `slow128k` first `2.0 s` max delay `3.8 s`, `wan2m` `27.2 s` `0.23 MB/s` max delay `0.4 s`, `wan8m` `13.7 s` `0.92 MB/s` max delay `0.4 s`, `wan8mloss` `15.9 s` `0.79 MB/s` max delay `0.4 s`, `cut` `55.7 s` `0.23 MB/s` `0` restarts, `met` `4.6 s` `0.91 MB/s`); `net-e2e` (`find` `20.1 s`, `code` `21.9 s`, `relay` `67.5 s`, `node` `73.9 s`, `off` `34.2 s`); `nearby-e2e --android` (`17` android checks and `3` androidChat checks, offline privileged container); delivery through a node was not tried between two computers or with a phone, nor the voice recording with a real microphone in this version.
- **Entry points:** `Chats` in the desktop app and the Android app; Android Share menu; notifications.
- **Owning files:** `linux/src/services/gd_chat*.c`, `gd_mail.c`, `linux/src/nearby/tr_person.c`, `tr_card.c`, `desktop/src/ui/chat/`, `desktop/src/shared/hub/chat-model.js`, `android/.../chat/`, `android/.../ui/chat/`.
- **Status:** `beta`

### Chat on All Your Devices

- **Area / Module:** `linux/`, `android/`
- **Purpose:** The devices with one username and passkey are one person: they share a random person key and, through the service `sync`, messages, states, contacts, friends and requests, block, accept, clear, the `Calls from` choice and media up to 1 MB. Any own device that has a message delivers it, so a phone that wrote and went offline needs nothing more.
- **Marks:** Clock (only here), one tick (an own computer or a node has it), two dim ticks (delivered), two bright ticks (read).
- **Limits:** Only own devices hold and deliver the history; a node holds only waiting messages, sealed. Over Bluetooth no media is copied between own devices. Own devices older than this version do not sync friends.
- **Tested:** Automated tests (`test_sync`, `test_person`, `SyncTest`, `PersonTest`, `nearby-e2e`); not tried on real devices.
- **Entry points:** None: it runs by itself.
- **Owning files:** `linux/src/services/gd_sync*.c`, `gd_chat_sync.c`, `android/.../chat/{SyncService,SyncStore}.kt`, `android/.../nearby/{Person,PersonCard}.kt`.
- **Status:** `beta`

### Calls

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** Call a person from their chat with sound, and add the camera or the screen when wanted. It takes the place of `Talk live`.
- **What it does:** It rings on every device of the other person in reach for 45 s; the first that answers takes it. Each side can mute, add or stop its camera and add or stop its screen. Each side can ask to see or to control the other's screen, and the other decides each time. Opening a screen without a call uses Live Screen below, which runs in its own session beside a call. For each person `Calls from` is Ring (default) or Off.
- **Limits:** One to one, no group and no recording. The computer needs the desktop app. On a phone, control needs the accessibility service and Android asks each time before the screen is shared; a locked phone ends the sharing. Both sides need this version. A call over the Internet needs a direct way or a node: without one the call says "No direct way to <name>. A computer in node mode would help." There is no TURN server. The Android app is about 35 MB larger (WebRTC library; debug APK).
- **Tested:** Automated tests with a fake connection and faked sound (`test_call`, `CallTest`, `ChatScreensTest`, `desktop/test/call.test.tsx`); `CallPeerTest` (two ends in one app, on an emulator). On real devices (Pixel 5, OnePlus 8T, Linux): sound, camera, ringing also asleep, the phone's screen and control of it; not over mobile data.
- **Entry points:** `Call` in a chat, the person's page, the notification of a ringing call.
- **Owning files:** `linux/src/services/gd_call*.c`, `desktop/src/ui/call/`, `android/.../call/`, `android/.../ui/call/`.
- **Status:** `beta`

### Live Screen

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** See and control another device's screen in its own session beside a call (contract R21), so a call and a live screen can run at the same time and end independently.
- **What the owner chooses:** When viewing (`want: "view"`), the owner chooses whether to share the whole screen or a single window (via Electron's source picker / Wayland portal on desktop, or Android's projection config on API 34+). When control is wanted (`want: "control"`), only the whole screen is shared and control is allowed on consent. A friend's computer or phone gets 45 s to answer (`Open` / `Share screen` / `Allow control`); an own unlocked phone starts with still pictures and asks once per session for smooth video (or skips the prompt when `PROJECT_MEDIA` is allowed via adb). An active `window` share automatically refuses `ask control`.
- **Limits:** No browser tab sharing. Control is available for the whole screen only (not a single window). One live screen session at a time (`busy` within mode `screen`; a phone already sharing its screen in a call also answers `busy`). Before smooth video is approved (or while the peer sends pictures), the viewer shows slow still pictures. Android's projection cannot run in both a call and a live screen at once. On Linux, desktop Wayland uses the system portal picker.
- **Tested:** Unit tests (`test_call` including `test_both` and `test_friend_computer`, `test_remote_wire`, `test_nearby_notify`, `LiveTest`, `CallTest`, `OwnControlTest`, `desktop/test/live.test.tsx`, `desktop/test/call.test.tsx`, `desktop/test/devices.test.tsx`); `desktop-shots` (`18` screenshots in `dist/shots-live`, 0 errors, 0 overflow); `android-shots` (`MainScreensTest#live` passed at `360dp` and `font150`, `18` `live-*` PNGs inspected cleanly); `check_ui.py --base main` (`0` findings).
- **Since 3.6.0:** On the LAN a phone's screen is sent with its longest side at 1920 (1280 before), at most 12 Mbit/s, H.264 high profile first; both viewers show pictures a second and delay, and say when only slow pictures come. A friend's finger is checked against Lightsout's own window at each press and every 250 ms.
- **Not tested yet:** the smoothness and delay of 3.6.0 on a Pixel 5 (goal: 50 pictures a second, 120 ms from a tap), Pixel 5 LAN `>= 25 fps` / `getStats` before/after measurement (blocked because 3.3.0 release apps are currently installed on both Pixel 5 and this host), lip-sync listening check with `WebRTC-ForcePlayoutDelay/min_ms:0,max_ms:60/`, real Bluetooth adapter post-reboot stability check, and KDE/GNOME Wayland interactive window picker.
- **Entry points:** `See live` and `Control` on device pages/rows and sheets, `LivePage` / `LiveScreen`, `LiveBar`, `AskLive` / `LiveAsk`, `live/*` local hub API.
- **Owning files:** `linux/src/services/gd_call*.c`, `linux/src/nearby/tr_nearby_notify_access.c`, `desktop/src/main/{share,calls}.ts`, `desktop/src/ui/live/`, `android/.../call/{CallDesk,ScreenShare,CallPeer,CallCapture}.kt`, `android/.../live/`, `android/.../ui/live/`.
- **Status:** `beta`

### One Code

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** Be found by somebody on another network by sending them one text, or a picture of its QR code, instead of spelling a username and a device code.
- **What it does:** `lightsout://me/…` carries the username, device name and id, up to 6 addresses (local, Tailscale, public) and up to 2 nodes. Pasting it, opening it as a link or loading its QR picture finds the device and offers `Add as a friend`, an ordinary friend request. Old addresses do not matter: then the search by username and code runs. Contract R13 in [`reach.md`](../reach.md).
- **Limits:** It holds no secret and gives no access, but whoever reads it learns the username, name and addresses. It is not signed; every connection proves the device id by its key. A hidden device (`Nobody`) makes none.
- **Tested:** `test_invite`, `test_net`, `InviteTest`, `desktop/test/devices.test.tsx`, a shared fixture, `net-e2e` story `code` on one computer; not tried between two real devices, nor scanned by a camera.
- **Entry points:** `Add a person` and `My code` (desktop, Android), `Copy my code`, Android Share menu and gallery pictures, `lightsout://me/` links, `ghostdesk code`, `ghostdesk nearby add <code>`.
- **Owning files:** `linux/src/nearby/tr_invite.c`, `linux/src/net/gd_net_invite.c`, `desktop/src/ui/devices/AddPerson.tsx`, `desktop/src/ui/qr.ts`, `android/.../nearby/Invite.kt`, `android/.../ui/qr/`.
- **Status:** `beta`

### Profile Picture

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** Recognise people in the lists, chats and calls.
- **What it does:** Set, change or remove a picture on phone or computer. It is made anew as a 256 px JPEG of at most 48 KB without metadata, signed with the person key, and sent to own devices and friends (service `face`, contract R14). Strangers see the first letter.
- **Limits:** Not over Bluetooth. A friend with an older version sees the letter.
- **Tested:** `test_face`, `FaceTest`, `desktop/test/{settings,chat}.test.tsx`, `nearby-e2e` step `face`; the phone's screens and crop gestures and two real devices were not tried.
- **Entry points:** The account settings of the desktop app and the Android app.
- **Owning files:** `linux/src/services/gd_face*.c`, `desktop/src/ui/settings/FaceDialog.tsx`, `desktop/src/ui/parts/{Avatar.tsx,Face.ts}`, `android/.../face/`, `android/.../ui/account/FaceCrop.kt`.
- **Status:** `beta`

### Walkie-Talkie

- **Area / Module:** `linux/`, `android/`, `web/`
- **Purpose:** Talk to the people around you by holding a button: channels with up to 16 members, one speaker at a time, invitations.
- **Channels:** A channel somebody opens is seen by every device nearby and anybody nearby can join, also a stranger while their `Who can reach this device` is `Everyone nearby`. The owner may lock it: then joining asks the owner. Open is the default. Seeing channels needs no switch; `Tell me about new channels nearby` (on by default) only turns notices and invitations off.
- **Limits:** 60 s a talk, then 1 s pause. Opus at about 24 kbit/s while all members have it, otherwise uncompressed. Voice is never stored. The microphone is open only while the button is held.
- **Tested:** Automated tests with faked sound (`test_walkie`, `test_walkie_room`, `test_voice`, `test_jitter`, `WalkieTest`, `WalkieRoomTest`, `tests/hub-walkie.test.mjs`, `desktop/test/walkie.test.tsx`); not tried on real devices yet.
- **Entry points:** `Channels` on the Chats page of the phone and the desktop app.
- **Owning files:** `linux/src/services/gd_walkie*.c`, `gd_voice.c`, `gd_audio_io.c`, `gd_jitter.c`, `desktop/src/shared/hub/walkie-model.js`, `android/.../walkie/`, `android/.../ui/walkie/`.
- **Status:** `beta`
