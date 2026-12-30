# Feature catalog

Canonical inventory of every user-facing and system feature in Lightsout and its purpose.
Governed by [`icm/_rules/12-feature-catalog.md`](../_rules/12-feature-catalog.md).

Update this file in the same change whenever a feature is added, changed, renamed, or removed.

## Summary table

| Feature | Area / Module | Purpose | Entry points | Status |
|---|---|---|---|---|
| P2P Desktop & Audio Streaming | `tailrtc/`, `shared/`, `linux/`, `windows/`, `web/` | Low-latency encrypted peer-to-peer screen, input, and audio streaming without central relay servers. | Web viewer, `POST /api/offer` | `active` |
| Direct Network & Tailscale Access | `linux/`, `windows/`, `web/`, `android/`, `desktop/` | Connect over private Tailscale HTTPS (with IP-bound direct fallback when Serve is unavailable) or local LAN/VPN with a masked access code or browser link. The browser link (`Direct link`) is on by default on computers since 3.2.0. | `ghostdesk up`, `ghostdesk status`, `ghostdesk code`, `ghostdesk link`, `/T/<code>`, 3-dots `Copy remote desktop URL`, `Let browsers in with a link` | `active` |
| Single Combined Portal Authorization | `linux/` | Authorize physical + virtual Wayland capture and input in a single persistent consent flow without repeated popups. | `ghostdesk authorize`, pooled portal session | `active` |
| Session Modes & Screen-Off Privacy | `linux/`, `web/` | Switch between active physical desktop, screen-off virtual display, or isolated headless Wayland session. | Web/Hub UI, `ghostdesk session`, `POST /api/session/mode` | `active` |
| Quality Setting | `linux/`, `windows/`, `web/` | Choose the resolution (360p, 480p, 720p, 1080p or Native) and the refresh rate (30, 60 or Auto), or Data Saver. One saved choice, applied live where the host allows it. | Connection card, Control Center, `POST /api/sessions/<id>/stream` | `active` |
| Control Center | `web/` | One page for session, stream, input and host controls. | `#controlCenterButton`, `⋯` menu | `active` |
| Virtual Gamepad | `web/`, `android/`, `linux/` | On-screen or Bluetooth controller for the Linux host, over the stream or without a picture. | `#gamepadButton`, `#gamepadLayer`, `Remote` | `active` |
| Remote Screen Lock & PAM Unlock | `linux/`, `web/` | Power down/wake the physical monitor and unlock a locked KDE/Linux session safely from the viewer. | `ghostdesk screen`, `POST /api/power/screen`, `POST /api/session/unlock` | `active` |
| Native Hub UI & SNI System Tray | `linux/` | Pure-C11 `sd-bus` SNI system tray icon and menu launching `ghostdesk-desktop` (Cairo Wayland panel retired in 2.4.0). | `ghostdesk panel`, desktop launcher, SNI tray | `active` |
| Headless CLI Daemon | `linux/` | Run Lightsout on servers or over SSH with zero GUI toolkit dependencies. | `ghostdesk-cli up`, `stop`, `status`, `code`, `link`, `cast` | `active` |
| SHA-256 Verified OTA Updates | `linux/`, `scripts/`, `.github/` | Deliver one-click, checksum-verified updates of the host, its web files, icons and (since 3.2.0) the desktop app, without terminal prompts or root. | Hub UI Update button, `ghostdesk update`, `/api/update/*` | `active` |
| Top Dock, Overflow Menu & Stats HUD | `web/` | Keep `fps` and `ms` visible, in the dock or in the HUD above it, with a compact dock and `⋯` menu on small or touch screens. | `#toolbar`, `#dockMoreButton`, `#statsHud`, `#revealBar` | `active` |
| Rich Touch Keyboard (`Fn` / `F*`) | `web/` | Give mobile/tablet users fast access to `F1`–`F12`, navigation keys (`Home`/`End`/`PgUp`/`PgDn`), and OS-aware shortcuts. | Keybar `Fn` and `F*` toggles | `active` |
| Touch Pointer Mode (virtual mouse) | `web/` | Defaults to Trackpad mode (virtual mouse buttons hidden); switch to buttons or direct touch in Control Center. | Control Center `Input`, dock `Mouse` button | `active` |
| Bidirectional Clipboard & Image Paste | `linux/`, `web/`, `android/` | Sync clipboard text between host and client (skipping password-manager items) and paste images directly to host. | `#clipboardButton`, `POST/GET /api/clipboard`, `/api/clipboard/image`, `0x12`/`0x15` frames | `active` |
| File Send, Drag-and-Drop & Host Download | `linux/`, `web/`, `android/` | Send files via drag-and-drop, picker, or Android Share Sheet, and download files copied on the Linux host. | `#sendFileButton`, `POST /api/files/upload`, `GET /api/files/download`, `0x13` frame | `active` |
| Wake-on-LAN & mDNS Discovery | `linux/`, `windows/` | Discover nearby hosts on LAN and wake sleeping cached peers directly or via an online relay peer. | `POST /api/wake`, mDNS `_ghostdesk._tcp.local` | `active` |
| Native Android Companion App | `android/` | Find computers or add them by link, control and view them, use chat, walkie-talkie, folders and remote, share files and install APK updates. | `MainActivity`, `HubScreen`, `ViewerActivity`, `SettingsSheet` | `active` |
| One-Line Linux Installer | `install.sh`, `.github/` | Stop/remove any existing Lightsout install, download the latest verified `.deb`, install, start the user service, and run `ghostdesk authorize` in one command. | `install.sh` (GitHub Release asset) | `active` |
| GitHub Pages Landing Site | `site/`, `.github/` | Present Lightsout online with a copyable `install.sh` command and dynamic latest-release download cards using Tailwind CSS and Font Awesome. | `site/index.html`, `.github/workflows/pages.yml` | `active` |
| Issue Info Diagnostics | `linux/`, `web/` | Surface a clean redacted diagnostics popup for troubleshooting without exposing secrets or raw passwords. | Web/Hub `Issue Info` button | `active` |
| Windows Host & Control Panel | `windows/` | Native Win32/Direct2D host, virtual display, UIA drop probing, and control panel matching Linear/Obsidian Dark styling. | Windows executable & installer | `active` |
| Remote File Browser Drawer | `linux/`, `web/` | Browse and manage host directories (`$HOME`, `Desktop`, `Downloads`) directly inside the viewer. | Planned viewer drawer | `planned` |
| KDE Dolphin D-Bus Drop Probe | `linux/` | Drop dragged files directly into the open Dolphin folder under the cursor on KDE Plasma Wayland. | `tr_drop_target_probe()` | `planned` |
| Nearby Devices & Direct Sharing | `linux/`, `android/` | Find Lightsout devices on every network the computer or phone is on, also behind a second router, without multicast, or on Tailscale; send files, pair devices of one account and tap `Scan nearby` to search at once. | Panel and app lists, `Scan nearby`, file manager menu, Android Share menu, `ghostdesk nearby`, `ghostdesk send` | `beta` |
| Devices Without a Shared Network | `linux/`, `android/`, `web/` | Find and reach a device over Bluetooth (enabled by default on Android) when there is no common Wi-Fi or Tailscale, and open a direct Wi-Fi network for large things. | Device lists, `Scan nearby`, `Find devices without Wi-Fi`, hub Bluetooth switch, service `link` | `beta` |
| Friends | `linux/`, `android/`, `desktop/` | One entry for each person; a friend may chat and call, and other things after a question, without your account. A friend's phone can be seen and controlled after its owner's yes. | Device lists, person page, notifications | `beta` |
| Chat | `linux/`, `android/`, `desktop/` | Conversations between people, with text, emoji, photos, files, voice messages, delivery and read marks. | `Chats` in the desktop app and the Android app | `beta` |
| Chat on All Your Devices | `linux/`, `android/` | Share one chat history between a person's own devices and let any of them deliver. | By itself, between paired own devices | `beta` |
| Calls | `linux/`, `android/`, `desktop/` | Call a person with sound, add camera or screen, ask to see or control the other screen. `Call` is on the rows and pages of people; live screen viewing and control without a call use `Live Screen`. | `Call` in a chat, the person's page | `beta` |
| Live Screen | `linux/`, `android/`, `desktop/` | See and control another device's screen in its own session beside a call (R21), choosing whole screen or one window when viewing. | `See live` and `Control` on devices and people | `beta` |
| QR Pairing | `linux/`, `android/`, `desktop/` | Become friends or join your own account by scanning a code instead of typing. A code can also be read from a picture, the clipboard or pasted text. | Settings and add menu | `beta` |
| Node | `linux/`, `desktop/`, `android/` | A computer keeps sealed messages for people who are away and passes connections on. | `Settings -> Node`, `ghostdesk node` | `beta` |
| Over the Internet | `shared/`, `linux/`, `android/`, `desktop/` | Find and reach people by username and device code without a server of ours; on by default since 3.2.0. | `Settings -> Over the internet`, `Add by username` | `beta` |
| Remote Control | `linux/`, `android/`, `web/` | Use a device as remote, trackpad, keyboard or gamepad for another without its screen. An own phone is controlled without a question. | Local hub page, Android app | `beta` |
| Bluetooth Controller | `android/` | Make the phone a Bluetooth remote, keyboard, mouse and gamepad for any device. | Android remote screen | `beta` |
| Walkie-Talkie | `linux/`, `android/`, `web/` | Push-to-talk channels that everybody nearby can see and join unless the owner locks them, with a notification `Reply`/`Stop` button on Android. | `Channels` on the Chats page, Walkie-talkie notification | `beta` |
| Shared Folders | `linux/`, `android/`, `web/` | Let ticked devices browse a folder and fetch or add files. | Local hub page, Android app | `beta` |
| Speaker Microphone and Webcam | `linux/`, `android/`, `web/` | Use another device as speaker, or a phone as microphone or webcam. | Local hub page, Android app | `beta` |
| Casting to a Browser | `linux/`, `web/` | Play media from a Linux computer in the browser of another. | `ghostdesk cast` | `beta` |
| Casting from the Hub | `linux/`, `web/` | Cast a file or a link from the hub page of a Linux computer to up to five devices and control it there. | Local hub page `Cast` | `beta` |
| Casting from Android | `android/` | Cast a video, song, picture or link from a phone to other devices and control it from the phone. | Device menu `Cast`, the cast screen, Android Share menu | `beta` |
| Android Cast Player | `android/` | Play what another device casts, in the app itself, with play, pause and seek from either side. | A cast from another device | `beta` |
| Android TV | `android/`, `linux/`, `web/` | Run Lightsout on a television as a place to cast to, with a start screen made for it. | The TV launcher | `beta` |
| TV Remote Navigation | `android/` | Use every screen with the remote of a television, including the viewer and the player. | A TV remote | `beta` |
| Folder Playing on TV | `android/`, `linux/` | Play a video, song or picture of a shared folder on the television: the sharing device casts it there. | `Play` in a shared folder on a TV | `beta` |
| View Screen | `linux/`, `android/`, `desktop/` | Get one full-resolution picture of another device's screen, to zoom, save or share. | Device menu `View screen` | `beta` |
| One Code | `linux/`, `android/`, `desktop/` | One text or QR code that finds a person, from any network. | `Add a person`, `My code`, `Copy my code`, `ghostdesk code`, `ghostdesk nearby add` | `beta` |
| Profile Picture | `linux/`, `android/`, `desktop/` | A person has a picture that own devices and friends see. | Account settings | `beta` |
| Clipboard to a Device | `linux/`, `android/`, `desktop/` | Put this device's clipboard into another own device's with one tap. | `Paste to clipboard` on a device's row or card | `beta` |
| Control Link for a Browser | `android/`, `site/` | Let somebody with only a browser see and control a phone, after the owner's yes. | `Remote control` settings, `Share a control link` | `beta` |
| Self-Hosted Relay Server | `relay/` | Ultra-minimal static Rust STUN/TURN relay and WebSocket signaling micro-server (`fayalrafa/lightsout-relay`) for CGNAT/4G fallback and multi-node discovery, with a fail-closed admin dashboard in `MODE=all`. | `docker run fayalrafa/lightsout-relay`, `relay/` | `active` |
| Relay Network | `relay/`, `linux/`, `desktop/`, `shared/` | Find relays and message nodes through master servers, closest first, and let suitable computers help. | `Settings -> Over the internet`, `Settings -> Node`, `ghostdesk internet status`, `ghostdesk node relay`, `ghostdesk node check`, `ghostdesk node traffic` | `beta` |
| Your Own Server | `relay/`, `linux/`, `android/`, `desktop/`, `shared/` | A relay, mailbox and meeting point for your devices and friends, with limits; carries everything where no direct connection works, over port 443 too. | `Settings -> Over the internet -> Servers`, `ghostdesk server`, `relay/DEPLOY.md` | `beta` |
| Desktop App | `desktop/`, `linux/` | Single desktop UI on Linux for devices, Tailscale peers, Copy remote desktop URL, chat, calls, node, people and QR codes, folders, walkie-talkie, remote and settings (`web/hub/` browser UI retired in 2.4.0; pure models moved to `desktop/src/shared/hub/`). | `ghostdesk panel`, tray, app menu | `beta` |
| Connection Details | `linux/`, `android/`, `desktop/` | See how a device is connected, through what, and how messages go when it is away; what cannot work is dimmed and says why. | Long press on a device or friend, `Connection`, `Info` in a chat | `beta` |
| Transfers | `linux/`, `android/`, `desktop/` | One list of running and past files; large ones pause, go on after a cut or a restart, and show their speed. | `Transfers` in the Devices bar, `ghostdesk nearby pause`, `ghostdesk nearby resume` | `beta` |

## Feature details

One file for each area, listed in [`features/CONTEXT.md`](features/CONTEXT.md).
