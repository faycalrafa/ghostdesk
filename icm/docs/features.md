# Feature catalog

Canonical inventory of every user-facing and system feature in Lightsout and its purpose.
Governed by [`icm/_rules/12-feature-catalog.md`](../_rules/12-feature-catalog.md).

Update this file in the same change whenever a feature is added, changed, renamed, or removed.

## Summary table

| Feature | Area / Module | Purpose | Entry points | Status |
|---|---|---|---|---|
| P2P Desktop & Audio Streaming | `tailrtc/`, `shared/`, `linux/`, `windows/`, `web/` | Low-latency encrypted peer-to-peer screen, input, and audio streaming without central relay servers. | Web viewer, `POST /api/offer` | `active` |
| Direct Network & Tailscale Access | `linux/`, `windows/`, `web/`, `android/`, `desktop/` | Connect over private Tailscale HTTPS (with IP-bound direct fallback when Serve is unavailable) or local LAN/VPN with a masked access code or browser link. | `ghostdesk up`, `ghostdesk status`, `ghostdesk code`, `ghostdesk link`, `/T/<code>`, 3-dots `Copy remote desktop URL` | `active` |
| Single Combined Portal Authorization | `linux/` | Authorize physical + virtual Wayland capture and input in a single persistent consent flow without repeated popups. | `ghostdesk authorize`, pooled portal session | `active` |
| Session Modes & Screen-Off Privacy | `linux/`, `web/` | Switch between active physical desktop, screen-off virtual display, or isolated headless Wayland session. | Web/Hub UI, `ghostdesk session`, `POST /api/session/mode` | `active` |
| Quality Setting | `linux/`, `windows/`, `web/` | Choose the resolution (360p, 480p, 720p, 1080p or Native) and the refresh rate (30, 60 or Auto), or Data Saver. One saved choice, applied live where the host allows it. | Connection card, Control Center, `POST /api/sessions/<id>/stream` | `active` |
| Control Center | `web/` | One page for session, stream, input and host controls. | `#controlCenterButton`, `⋯` menu | `active` |
| Virtual Gamepad | `web/`, `android/`, `linux/` | On-screen or Bluetooth controller for the Linux host, over the stream or without a picture. | `#gamepadButton`, `#gamepadLayer`, `Remote` | `active` |
| Remote Screen Lock & PAM Unlock | `linux/`, `web/` | Power down/wake the physical monitor and unlock a locked KDE/Linux session safely from the viewer. | `ghostdesk screen`, `POST /api/power/screen`, `POST /api/session/unlock` | `active` |
| Native Hub UI & SNI System Tray | `linux/` | Pure-C11 `sd-bus` SNI system tray icon and menu launching `ghostdesk-desktop` (Cairo Wayland panel retired in 2.4.0). | `ghostdesk panel`, desktop launcher, SNI tray | `active` |
| Headless CLI Daemon | `linux/` | Run Lightsout on servers or over SSH with zero GUI toolkit dependencies. | `ghostdesk-cli up`, `stop`, `status`, `code`, `link`, `cast` | `active` |
| SHA-256 Verified OTA Updates | `linux/`, `scripts/`, `.github/` | Deliver one-click, signature/checksum-verified in-app updates and icon sync without terminal prompts or root. | Hub UI Update button, `ghostdesk update`, `/api/update/*` | `active` |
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
| Nearby Devices & Direct Sharing | `linux/`, `android/` | Find Lightsout devices on LAN, Tailscale, or mesh gossip (multi-IP `hello` sharing + persisted Tailscale peer IPs on Android) and stay visible in the background by default; send files, auto-pair same account, and tap `Scan nearby` to refresh immediately. | Panel and app lists, `Scan nearby`, file manager menu, Android Share menu, `ghostdesk nearby`, `ghostdesk send` | `beta` |
| Devices Without a Shared Network | `linux/`, `android/`, `web/` | Find and reach a device over Bluetooth (enabled by default on Android) when there is no common Wi-Fi or Tailscale, and open a direct Wi-Fi network for large things. | Device lists, `Scan nearby`, `Find devices without Wi-Fi`, hub Bluetooth switch, service `link` | `beta` |
| Friends | `linux/`, `android/` | Let another person's device use chat, walkie-talkie and, after a question, more, without your account. | Panel `⋯`, Android app | `beta` |
| Chat | `linux/`, `android/`, `web/` | Conversations between people, with text, emoji, photos, files, voice messages, delivery and read marks. | `Chats` in the desktop app and the Android app | `beta` |
| Chat on All Your Devices | `linux/`, `android/` | Share one chat history between a person's own devices and let any of them deliver. | By itself, between paired own devices | `beta` |
| Talk Live | `linux/`, `android/`, `desktop/` | Talk to one person live from inside their chat. | `Talk live` in a chat | `beta` |
| Remote Control | `linux/`, `android/`, `web/` | Use a device as remote, trackpad, keyboard or gamepad for another without its screen. | Local hub page, Android app | `beta` |
| Bluetooth Controller | `android/` | Make the phone a Bluetooth remote, keyboard, mouse and gamepad for any device. | Android remote screen | `beta` |
| Walkie-Talkie | `linux/`, `android/`, `web/` | Push-to-talk channels for your devices and friends, including a notification `Reply`/`Stop` button on Android to talk without leaving the current screen. | Local hub page, Android app, Walkie-talkie notification | `beta` |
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
| Desktop App | `desktop/`, `linux/` | Single desktop UI on Linux for devices, Tailscale peers, Copy remote desktop URL, chat, folders, walkie-talkie, remote and settings (`web/hub/` browser UI retired in 2.4.0; pure models moved to `desktop/src/shared/hub/`). | `ghostdesk panel`, tray, app menu | `beta` |

## Feature details

### P2P Desktop & Audio Streaming

- **Area / Module:** `tailrtc/`, `shared/`, `linux/`, `windows/`, `web/`
- **Purpose:** Stream video, remote audio (Opus), mouse/touch/keyboard input, and binary control data directly between peers over WebRTC DTLS/SRTP/SCTP with zero relay account or telemetry.
- **Entry points:** Web viewer canvas, `POST /api/offer`, WebRTC data channel.
- **Owning files:** `tailrtc/src/tailrtc.c`, `shared/TailOpus.c`, `linux/src/host/tr_host_media.c`, `web/session.js`, `web/codec.js`.
- **Status:** `active`

### Direct Network & Tailscale Access

- **Area / Module:** `linux/`, `windows/`, `web/`
- **Purpose:** Allow secure remote access over Tailscale Serve HTTPS (`7443`) or direct LAN/VPN (`7442`/`7444`) with a short session token. When `tailscale serve` is unavailable, `tr_host_access_grant()` falls back to an IP-bound 64-hex token on a temporary direct HTTP listener (`http://<peer-ip>:<port>/t/<token>`), handled identically on Android (`NearbyAccess.kt`). Each computer's 3-dots menu on Android and Desktop includes **Copy remote desktop URL** (with `/t/<token>` attached; marked `EXTRA_IS_SENSITIVE` on Android 13+, copied in Electron main process on Desktop).
- **Entry points:** `ghostdesk up`, `ghostdesk status`, `ghostdesk code`, `ghostdesk link`, `/T/<code>`, `POST /api/auth`, 3-dots `Copy remote desktop URL`.
- **Owning files:** `linux/src/host/{tr_host_http,tr_host_access}.c`, `linux/src/nearby/tr_nearby_access.c`, `linux/src/cli_commands.c`, `linux/src/tr_tailscale.c`, `web/api.js`, `android/.../nearby/NearbyAccess.kt`, `android/.../ui/hub/{HubConnect,DeviceSheet,HubViewModel}.kt`, `desktop/src/main/{calls,state,main}.ts`.
- **Status:** `active`

### Single Combined Portal Authorization

- **Area / Module:** `linux/`
- **Purpose:** Avoid repeated Wayland permission popups across Data Saver toggles, virtual displays, and reconnects by registering `ghostdesk` with the portal Registry and pooling a combined `MONITOR | VIRTUAL` session (falling back to `MONITOR` only when unsupported).
- **Entry points:** `ghostdesk authorize`, automatic session open in `tr_portal_phys_acquire()`.
- **Owning files:** `linux/src/capture/tr_portal_session.c`, `linux/src/capture/tr_portal_virtual.c`, `linux/src/capture/tr_capture_pipewire.c`, `linux/src/capture/tr_capture_hypr.c`, `linux/src/cli_commands.c`.
- **Status:** `active`

### Session Modes & Screen-Off Privacy

- **Area / Module:** `linux/`, `web/`
- **Purpose:** Let users control the live desktop (`open_physical`), work privately on a virtual display with the physical monitor powered off (`open_virtual_privacy`), or launch an isolated headless Wayland session (`new_isolated`).
- **Entry points:** Control Center `Session`, connection card, Hub session mode selector, `ghostdesk session <open|virtual|new|stop-isolated|status>`, `POST /api/session/mode`.
- **Owning files:** `linux/src/host/tr_host_session_ctrl.c`, `linux/src/session/tr_isolated_session.c`, `web/session-controls.js`.
- **Status:** `active`

### Quality Setting

- **Area / Module:** `linux/`, `windows/`, `web/`
- **Purpose:** Two menus tune sharpness, smoothness and data use: resolution 360p, 480p, 720p, 1080p or Native (the full desktop), and refresh rate 30, 60 or Auto (the highest both sides support). Each size has a bitrate limit, from 1.5 to 14 Mbps at 30 and 60 fps; Native has none. The Data Saver switch fixes 720p, up to 30 fps and 2.5 Mbps, and turning it off returns to the last choice. Older choices are carried over; with none, Native and Auto are used. A Linux host changes size, frame rate and bitrate live; on other hosts a size change reconnects.
- **Limits:** 30 and 60 are held exactly on Linux hosts only, and Auto is a maximum. The picture keeps the desktop's shape, so a 16:10 screen at 720p is 1152×720. A size above the viewer's own screen is not sent.
- **Entry points:** Connection card, Control Center `Stream`, `POST /api/sessions/<id>/stream`.
- **Owning files:** `web/quality.js`, `web/quality-menus.js`, `web/panels.js`, `web/panel-stream.js`, `web/session-controls.js`, `linux/src/host/tr_host_offer.c`, `linux/src/host/tr_host_sessions.c`, `linux/src/session/tr_game_presets.c`.
- **Status:** `active`

### Control Center

- **Area / Module:** `web/`
- **Purpose:** Hold in one page what the stream panel and settings dialog held. `Session`: session mode, physical screen on/off, unlock when locked, end isolated session. `Stream`: quality, stats HUD, and advanced codec, HDR and readings. `Input`: touch pointer mode, Ctrl/Cmd swap, Ctrl+Alt+Del (Windows host) and Generic controller mapping, each shown only where it applies. `Host`: access code, updates, Wake-on-LAN peers, version and licence.
- **Entry points:** `#controlCenterButton`; on small or touch screens the `⋯` menu.
- **Owning files:** `web/control-center.js`, `web/session-controls.js`, `web/panel-stream.js`, `web/panels.js`, `web/controls.css`.
- **Status:** `active`

### Virtual Gamepad

- **Area / Module:** `web/`, `android/`, `linux/`
- **Purpose:** Play games from a phone or tablet. Xbox and PlayStation presets appear to the host as real controllers (virtual `uinput` devices); the Generic preset sends keyboard keys and mouse buttons, remappable in Control Center. Components (sticks, D-pad, face, centre, shoulders) can be moved, resized or hidden per preset and orientation, saved on the device. A double tap on a stick presses it (L3/R3).
- **Physical controller:** One paired with the phone takes over at its first button press, with the last chosen type, and hides the on-screen controls. Triggers keep their full range. Turning it off lasts until a type is chosen or the controller reconnects. If it disconnects, held controls are released and the on-screen ones return. Buttons map by position.
- **Availability:** Android app only (the button needs the app bridge). Xbox and PlayStation presets need a Linux host with access to `/dev/uinput`; a Windows host offers Generic only. When access is missing, the controller menu offers a command to copy.
- **Host access:** The `.deb` installs `60-ghostdesk-uinput.rules`, which grants the user of the active local session access to `/dev/uinput`. Any program that user runs can then create virtual input devices. An OTA update cannot install the rule.
- **Limits:** No rumble (the phone only vibrates on presses), gyro or touchpad, and no relative mouse look. Games that read PlayStation pads through `hidraw` will not see it. The host allows four pads and releases held controls after 1 s without updates.
- **Tested:** Linux lists both pad types as joysticks on KDE neon. Not tested with Steam or real games, on a real phone, or on any other Linux distribution.
- **Without a picture:** The `Remote` screens of the hub page and the Android app send the same pad to a Linux computer; not tried on real devices yet.
- **Entry points:** `#gamepadButton`, `#gamepadMenu`, `#gamepadLayer`; data channel messages `0x20` connect, `0x21` state, `0x22` disconnect; `gamepad` in `GET /api/status`.
- **Owning files:** `web/gamepad*.js`, `web/gamepad.css`, `linux/src/input/tr_gamepad.c`, `linux/src/host/tr_host_media.c`, `linux/packaging/60-ghostdesk-uinput.rules`, `android/.../ui/viewer/ViewerClipboardBridge.kt`, `ViewerController.kt`, `ControllerState.kt`, `ViewerHaptics.kt`.
- **Status:** `active`

### Remote Screen Lock & PAM Unlock

- **Area / Module:** `linux/`, `web/`
- **Purpose:** Turn the physical monitor off/on via DPMS and unlock a locked Linux desktop remotely with auth-gated, rate-limited PAM verification that zeroes password buffers via `explicit_bzero()`.
- **Entry points:** `ghostdesk screen <on|off|status>`, `POST /api/power/screen`, `POST /api/session/unlock`.
- **Owning files:** `linux/src/session/tr_kde_power.c`, `linux/src/session/tr_session_lock.c`, `web/session-controls.js`.
- **Status:** `active`

### SNI System Tray (Cairo Panel Retired)

- **Area / Module:** `linux/`
- **Purpose:** Pure-C11 `sd-bus` SNI system tray icon. The Cairo Wayland panel (`linux/src/panel/`, `--classic`, `--render-preview`, `test_panel_*`) was retired in 2.4.0 in favor of `ghostdesk-desktop`; `ghostdesk panel` now launches `ghostdesk-desktop`.
- **Entry points:** `ghostdesk panel`, `linux/packaging/ghostdesk.desktop`, SNI tray menu.
- **Owning files:** `linux/src/tray/tr_tray_sni.c`, `linux/src/cli_desktop.c`.
- **Status:** `active` (Cairo panel: `retired`)

### Headless CLI Daemon

- **Area / Module:** `linux/`
- **Purpose:** Offer a lightweight server/SSH binary (`ghostdesk-cli`) compiled with `-DGHOSTDESK_ENABLE_HUB_UI=OFF` and zero GUI toolkit dependencies.
- **Entry points:** `ghostdesk-cli up|start|stop|status|code|link|authorize|update|nearby|send|cast`.
- **Owning files:** `linux/src/main.c`, `linux/src/cli_commands.c`, `linux/CMakeLists.txt`.
- **Status:** `active`

### SHA-256 Verified OTA Updates

- **Area / Module:** `linux/`, `scripts/`, `.github/`
- **Purpose:** Fetch `latest.json` from GitHub Releases, verify SHA-256 checksums, atomically activate `~/.local/share/ghostdesk/ota/current`, sync user-space icons, and cleanly restart without requiring `sudo` or a terminal.
- **Entry points:** Hub UI Update button, `ghostdesk update [--check]`, `POST /api/update/install`.
- **Owning files:** `linux/src/host/tr_ota.c`, `linux/src/host/tr_update.c`, `.github/workflows/release.yml`.
- **Status:** `active`

### Top Dock, Overflow Menu & Stats HUD

- **Area / Module:** `web/`
- **Purpose:** Give immediate feedback on smoothness and latency. With the stats HUD off, `fps`/`ms` sit in the dock, and in the reveal handle when the dock is collapsed. With it on, the HUD takes the top slot above the dock, the dock moves below it and the duplicate dock readout is hidden; the collapsed dock then shows a plain tab with a grip. `ms` is the measured delay, not the ping: host encoding, half the round trip, buffering and decoding for video; packet time, half the round trip, buffering and the output device for sound. The HUD shows both, the dock the slower one. On small or touch screens (`<= 720px` or coarse pointer) the dock keeps Pin, `fps`/`ms`, Mouse, Controller (Android app) and `⋯`; the menu holds Keyboard (while the controller is on), Display, Sound, Clipboard, Send file, Control Center, Host updates and, without touch, Full screen. Panels open in the browser Top Layer above the stream.
- **Entry points:** `#toolbar`, `#toolbarStats`, `.revealStats`, `#statsHud`, `#dockMoreButton`, `#dockMoreMenu`.
- **Owning files:** `web/index.html`, `web/dock-menu.js`, `web/overlay.js`, `web/latency.js`, `web/panels.js`, `web/dock.css`.
- **Status:** `active`

### Rich Touch Keyboard (`Fn` / `F*`)

- **Area / Module:** `web/`
- **Purpose:** Make desktop apps and terminals usable from phones and tablets by toggling the extra key rows into `F1`–`F12` (`F*`) or navigation/editing/shortcut keys (`Fn`: `Home`, `End`, `PgUp`, `PgDn`, `Ins`, `PrtSc`, `Bksp`, `Enter`, `^C`/`^V`/`^X`/`^Z`/`^A` or `⌘`).
- **Entry points:** Bottom-row `Fn` and `F*` buttons in the touch keybar.
- **Owning files:** `web/mobile-ui.js`, `web/i18n.js`, `web/style.css`.
- **Status:** `active`

### Touch Pointer Mode (virtual mouse)

- **Area / Module:** `web/`
- **Purpose:** Let touch users pick `Buttons` (trackpad with the floating mouse buttons), `Trackpad` (buttons hidden, to free screen space) or `Direct` touch. The choice persists locally.
- **Entry points:** Control Center `Input`, dock `Mouse` button.
- **Owning files:** `web/app.js`, `web/control-center.js`, `web/mobile-ui.js`.
- **Status:** `active`

### Bidirectional Clipboard & Image Paste

- **Area / Module:** `linux/`, `web/`, `android/`
- **Purpose:** Keep clipboard text synchronized between host and client via event-driven Wayland `ext_data_control_manager_v1` (avoiding `wl-paste` focus-stealing popups that close right-click menus), skip password-manager secrets (`x-kde-passwordManagerHint`), suppress echo loops, and allow pasting images directly into the host clipboard (`image/png`, `image/jpeg`, `image/webp`).
- **Entry points:** `#clipboardButton`, `#clipImageInput`, Android Hub `Paste to clipboard`, `GET/POST /api/clipboard`, `GET/POST /api/clipboard/image`, binary frames `0x12`/`0x15`, `window.GhostDeskAndroid`.
- **Owning files:** `linux/src/host/tr_host_clipboard.c`, `linux/src/transfer/tr_transfer_clipboard.c`, `linux/src/tr_clipboard_wayland.c`, `linux/protocols/ext-data-control-v1.xml`, `web/transfer-clipboard.js`, `web/transfer.js`, `android/app/src/main/java/com/ghostdesk/android/ui/viewer/ViewerClipboardBridge.kt`.
- **Status:** `active`

### File Send, Drag-and-Drop & Host Download

- **Area / Module:** `linux/`, `web/`, `android/`
- **Purpose:** Move files reliably across desktop and mobile: drag-and-drop or multi-file picker upload to host, Android Hub 3-dots `Share file` and Share Sheet upload via a background foreground service with in-app + notification progress bar and cancel button, and one-click client downloads when files are copied (`Ctrl+C`) on the Linux host (restricted to regular files under `$HOME`, 32 ephemeral tokens).
- **Entry points:** `#sendFileButton`, `#sendFileInput`, canvas drop zones, Android Hub `Share file`, `ACTION_SEND`/`ACTION_SEND_MULTIPLE`, `POST /api/files/upload`, `GET /api/files/download?token=...`, binary frame `0x13`.
- **Owning files:** `linux/src/host/tr_host_transfer.c`, `linux/src/transfer/tr_transfer_clipboard.c`, `web/transfer.js`, `web/transfer-queue.js`, `android/app/src/main/java/com/ghostdesk/android/data/FileTransferService.kt`, `android/app/src/main/java/com/ghostdesk/android/MainActivity.kt`.
- **Status:** `active`

### Wake-on-LAN & mDNS Discovery

- **Area / Module:** `linux/`, `windows/`
- **Purpose:** Advertise Lightsout hosts on the local network (`_ghostdesk._tcp.local`) and wake sleeping cached peers via direct magic packets or an online peer relay.
- **Entry points:** `POST /api/wake`, mDNS multicast responder.
- **Owning files:** `linux/src/mdns/tr_mdns.c`, `linux/src/wol/*.c`, `windows/host/WakeOnLAN.cpp`.
- **Status:** `active`

### Native Android Companion App

- **Area / Module:** `android/`
- **Purpose:** Give Android users a matte monochrome Material 3 hub that finds computers by itself or adds them by a pasted link or address, keeps one card for each computer and opens its fastest address, holds chat, walkie-talkie, shared folders, remote control, sound and camera screens, shares files and text with background progress, shows logs, installs APK updates from GitHub Releases, and opens a fullscreen viewer with clipboard bridging and downloads.
- **Entry points:** App launcher (`MainActivity`), the tabs Devices, Chats, Folders and Settings, `Add by link`, `LogsScreen`, `ViewerActivity`, `FileTransferService`, `ACTION_SEND`/`ACTION_SEND_MULTIPLE`.
- **Owning files:** `android/app/src/main/java/com/ghostdesk/android/`.
- **Status:** `active`

### One-Line Linux Installer

- **Area / Module:** `install.sh`, `.github/`
- **Purpose:** Let Linux users install or cleanly replace Lightsout with one copied command (`--headless`, `--no-authorize`, `--version`): stops/purges existing packages and stale OTA cache, downloads the matching `.deb` + `SHA256SUMS.txt`, verifies SHA-256, installs, enables/starts the systemd user service, runs `ghostdesk authorize` when Wayland/TTY is available, and prints `status` and `code`.
- **Entry points:** `curl -fsSL https://github.com/faycalrafa/ghostdesk/releases/latest/download/install.sh | bash`.
- **Owning files:** `install.sh`, `.github/workflows/release.yml`.
- **Status:** `active`

### GitHub Pages Landing Site

- **Area / Module:** `site/`, `.github/`
- **Purpose:** Lightweight landing site and download portal in Lightsout's Linear/Obsidian Dark palette (Tailwind CSS and Font Awesome CDNs): copyable Full/Headless `install.sh` commands, links to the release assets, and a page with the details of the newer features.
- **Entry points:** `site/index.html`, `site/features.html`, deployed by `.github/workflows/pages.yml`.
- **Owning files:** `site/index.html`, `site/features.html`, `site/CONTEXT.md`, `.github/workflows/pages.yml`.
- **Status:** `active`

### Issue Info Diagnostics

- **Area / Module:** `linux/`, `web/`
- **Purpose:** Display a concise redacted diagnostic snapshot in a popup modal so users can copy and report issues cleanly without leaking credentials.
- **Entry points:** Web/Hub `Issue Info` button.
- **Owning files:** `web/overlay.js`, `linux/src/util/tr_diag.c`.
- **Status:** `active`

### Windows Host & Control Panel

- **Area / Module:** `windows/`
- **Purpose:** Provide Windows 10/11 remote desktop hosting with Direct2D Linear/Obsidian Dark panel, virtual display management, UIA drop target probing, and updater/installer tooling.
- **Entry points:** `GhostDesk.exe`, Windows installer/service.
- **Owning files:** `windows/host/`, `windows/panel/`, `windows/installer/`.
- **Status:** `active`

### Remote File Browser Drawer

- **Area / Module:** `linux/`, `web/`
- **Purpose:** Let users browse, upload, and download files/folders inside allowed host roots (`$HOME`, `Desktop`, `Downloads`) directly from the web/Android viewer as a browser-compatible alternative to native drag-out.
- **Entry points:** Planned slide-out drawer (see [`file-transfer-feasibility.md`](file-transfer-feasibility.md)).
- **Owning files:** TBD (`linux/src/host/tr_host_transfer.c`, `web/`).
- **Status:** `planned`

### KDE Dolphin D-Bus Drop Probe

- **Area / Module:** `linux/`
- **Purpose:** Resolve the open Dolphin folder path under the cursor on KDE Plasma Wayland so dragged files drop directly into that directory instead of falling back to `~/Downloads`.
- **Entry points:** `tr_drop_target_probe()` (see [`file-transfer-feasibility.md`](file-transfer-feasibility.md)).
- **Owning files:** TBD (`linux/src/tr_drop_target_*.c`).
- **Status:** `planned`

### Nearby Devices & Direct Sharing

- **Area / Module:** `linux/`, `android/`
- **Purpose:** One list of your computers and phones and those around you: send files to any of them, control computers and reach the services listed below, without a cable or a cloud service.
- **Finding devices:** The panel and the app list other devices by name, type and device code. They appear and disappear by themselves. A device reachable in both ways is listed once.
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
- **In the background:** A computer receives whenever the Lightsout host runs, with the panel closed too; `ghostdesk nearby` lists devices and `ghostdesk nearby accept|refuse <transfer>` answers without a screen. A phone receives while the app is open, or always with `Receive in the background`, which shows a small permanent notification.
- **Who can reach this device:** `Everyone nearby`, `Paired devices only` or `Nobody`, in the panel, the app or with `ghostdesk nearby who everyone|paired|nobody`. The setting from 1.8 is kept. A change also ends a pairing in progress that another device started and that it no longer allows. With `Paired devices only`, others can neither ask to send nor to control nor to pair, and get no name when they ask who this is; the announcement on the local network still shows it. With `Nobody` the device is hidden: it is not announced and its port is closed. It still finds others; over Tailscale it asks them with a key made for that one question, so its device code is not shown. They do see its Tailscale address.
- **Safety:** Transfers are encrypted, and each device has its own lasting key. A name proves nothing, since anyone can choose any name: only a device code that matches the one on the other person's screen shows who is asking. Usernames are claims too. The panel, the app and `ghostdesk nearby` show this device's own code. A run in a name that looks like a device code is shown as `…`; a rough imitation, such as `O` for `0`, stays visible, but the real code is always shown with the word "Code". On Android, Accept, the settings buttons and the choice of a target do nothing for 0.7 s after they appear, or while another app covers the dialog. Accepting files never gives access to the screen, input or clipboard. A weak passkey now opens more than files: choose a long one. A computer accepts a connection from a Tailscale address only when it arrives through the network interface that holds its own Tailscale address, so a neighbour on Wi-Fi cannot use such an address. A Tailscale address that works is replaced only after it failed to answer once, so a device that passes connections on cannot put itself in between; what it would pass on stays encrypted for the real device. Repeated refused requests are blocked for ten minutes; a paired device is never blocked by its address. Of the eight connections at a time, at most three per address, the oldest one that has not said anything yet gives way to a new one, so silent strangers do not keep others out.
- **Firewall:** A firewall on the computer must allow TCP 7445 and UDP 5353 from the local network, and TCP 7445 from Tailscale. The access rules of the Tailscale network must allow port 7445 too, or the device does not appear. Lightsout cannot tell when one blocks them. If 7445 is already in use, another free port is taken; other devices then cannot find this one by asking over Tailscale, which always uses 7445.
- **Limits:**
  - Linux and Android only, on the same Wi-Fi, wired or Tailscale network, or nearby over Bluetooth (see Devices Without a Shared Network). Not over other VPNs or the open internet. Guest networks that keep devices apart need Tailscale on both.
  - Over Tailscale both devices need 1.8.0. Phones do not find other phones there. IPv6-only networks and Tailscale without a network interface (userspace mode) are not supported. A phone knows Tailscale by its two addresses, IPv4 and IPv6, so with IPv6 turned off in Tailscale it does not use it for sharing.
  - When Tailscale can connect two devices only through its relay, transfers work but are slower.
  - The file manager menu takes files, not folders or links. After a crash of the host it shows the last devices until the next start.
  - Files only, 256 per request. No folders, and an interrupted transfer starts again from the beginning.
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
- **Tested:** Two Linux hosts, and the Android code against a Linux host, in an isolated network on one computer: automatic pairing, direct files, access, removal and refusals; the Android screens on an emulator. The account, pairing by itself and control were not tried between real devices. Earlier versions were tried between a Pixel 5 and a KDE computer: on 2026-12-24 (v1.7.1) on one Wi-Fi and on 2026-12-25 over Tailscale, files both ways, unchanged. The menu was checked in the real Dolphin 26.12; GNOME Files and Nemo only through their script files.
- **Entry points:** Panel list, drop and account sheets, file manager menu `Send to Lightsout`, the app's Hub, first-start screen and settings, Android Share menu, notifications, `ghostdesk account`, `ghostdesk connect`, `ghostdesk nearby`, `ghostdesk send`, `/api/nearby*` (local only).
- **Owning files:** `linux/src/nearby/`, `linux/src/mdns/tr_mdns_browse.c`, `linux/src/host/tr_host_{nearby*,access,grants}.c`, `linux/src/cli_{nearby*,account}.c`, `android/app/src/main/java/com/ghostdesk/android/{nearby,ui/hub,ui/account,ui/nearby,ui/share}/`.
- **Status:** `beta`. Next steps: [`nearby-sharing-draft.md`](nearby-sharing-draft.md).

### Devices Without a Shared Network

- **Area / Module:** `linux/`, `android/`, `web/`
- **Purpose:** Two devices with no common Wi-Fi and no Tailscale still find each other and work together.
- **Over Bluetooth alone:** Pairing, friends, chat, remote control with gamepad, walkie-talkie (Opus), files up to 1 MiB together and listing shared folders. A device reached this way is marked `Bluetooth`.
- **Direct Wi-Fi:** Larger files, folder transfers and changes, speaker, microphone, webcam, casting and the screen make one side open a temporary Wi-Fi network (`Direct Wi-Fi` on the card). A computer hosts before a phone; a computer that would leave the Wi-Fi it uses asks first. A banner shows progress with `Cancel`; the network ends 60 s after its last use and the earlier Wi-Fi returns, also after a crash.
- **Switches:** Android: `Find devices without Wi-Fi` (shown even when Tailscale computers are listed, hidden once BLE is ready with discovered devices) and a setting, off until agreed; it asks for nearby-devices and Wi-Fi (or location) permissions and Bluetooth. Foreground scanning uses software filtering (`SCAN_MODE_LOW_LATENCY`, `MATCH_MODE_AGGRESSIVE`), cached `BluetoothDevice` + `ADDRESS_TYPE_RANDOM` fallback on API 33+, 10 s retry, and rotated RPA eviction; LAN/hotspot discovery uses `localInterfaceSubnets`, `MulticastLock`, debounced `NetworkCallback` restarts, and API 34+ `onServiceLost` re-watch. Linux: desktop app Bluetooth switch; Lightsout never powers an adapter by itself.
- **Limits:** Android 10 or newer; BlueZ on Linux, NetworkManager for the direct network. Windows has neither. Protocol in [`nearby-services.md`](nearby-services.md), B1 to B6.
- **Tested:** Automated tests (`test_ble`, `test_bt_services`, `test_hotspot`, `test_link`, `BleHintTest`, `BtServicesTest`, `LinkTest`, `NearbyDiscoverySubnetsTest`); real-device checks for 2.1.0 done.
- **Entry points:** Device lists, the app's Hub and Settings, `/api/hub/link/{cancel,bluetooth,bluetooth-on}`, the service `link`.
- **Owning files:** `linux/src/nearby/tr_ble*`, `tr_nearby_direct.*`, `linux/src/services/gd_link*`, `linux/src/util/gd_hotspot.*`, `android/.../nearby/{Ble*,Link*,NearbyDiscovery}.kt`, `android/.../ui/nearby/{BluetoothFind,LinkBanner}.kt`, `desktop/src/shared/hub/link-model.js`.
- **Status:** `beta`.

### Friends

- **Area / Module:** `linux/`, `android/`
- **Purpose:** Let another person's device use a few things without giving it your account. `Ask to be friends` asks its owner once, with name, username and device code; either side can end it at any time. Up to 64 friends.
- **What it allows:** Chat and, when it is on at both ends, the walkie-talkie start at once. Remote control, speaker and casting ask each time (remote control can be switched on for one friend); microphone and webcam always ask. A shared folder is seen only when the friend is ticked for it. Friendship never shows the screen and never accepts files.
- **Limits:** Linux and Android. An Android phone controlled by a friend keeps the friend out of Lightsout's own windows.
- **Tested:** Automated tests on Linux (`test_nearby_friends`) and Android unit tests; not tried on real devices yet.
- **Entry points:** The device's `⋯` button in the Linux panel (opens the local hub page), the Android app's device list, `POST /api/hub/friend`.
- **Owning files:** `linux/src/nearby/tr_nearby_friends.c`, `linux/src/host/tr_host_hub.c`, `desktop/src/shared/hub/`, `android/.../nearby/NearbyFriends.kt`.
- **Status:** `beta`

### Chat

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** Chat with people, not devices, without another service. It is the first tab and start page on phone and desktop (a TV keeps its start screen). One contact and one conversation for each person, whichever device wrote; own devices are never contacts.
- **What it carries:** Text, emoji, photos (sent as JPEG of at most 1600 px and 1 MB without location data; chosen as a file, the original goes, with a small picture of it), files, and voice messages of at most 5 minutes. Who is written to may answer without a question, on all own devices. A message can be quoted, gets one reaction from each side and can be deleted on the own devices. 1 to 3 emoji alone are shown large; the desktop has an emoji picker. The attach menu also has the requests to control their computer, see their screen and open their shared folders.
- **Where people meet:** The same network, Tailscale, Bluetooth or direct Wi-Fi. There is no server on the Internet.
- **Large files:** Above 1 MB (1 048 576 bytes) a file is an offer, fetched on tap straight from the device that has it while both are on, never over Bluetooth.
- **Limits:** One to one, up to 4000 characters; the newest 1000 messages with each contact are kept. A first message from somebody else waits for `Accept` or `Block`. A peer with an older version gets text only and stays a contact by device until updated.
- **Tested:** Automated tests (`test_chat`, `test_chat_store`, `test_chat_media`, `ChatTest`, `ChatStoreTest`, `ChatMediaTest`, `tests/hub-chat.test.mjs`, `desktop/test/chat.test.tsx`, `nearby-e2e --chat`); not tried on two real devices, nor with a real microphone.
- **Entry points:** `Chats` in the desktop app and the Android app; Android Share menu; notifications.
- **Owning files:** `linux/src/services/gd_chat*.c`, `linux/src/nearby/tr_person.c`, `tr_card.c`, `desktop/src/ui/chat/`, `desktop/src/shared/hub/chat-model.js`, `android/.../chat/`, `android/.../ui/chat/`.
- **Status:** `beta`

### Chat on All Your Devices

- **Area / Module:** `linux/`, `android/`
- **Purpose:** The devices with one username and passkey are one person: they share a random person key and, through the service `sync`, messages, states, contacts, block, accept, clear, `Talk live` choice and media up to 1 MB. Any own device that has a message delivers it, so a phone that wrote and went offline needs nothing more.
- **Marks:** Clock (only here), one tick (an own computer has it), two dim ticks (delivered), two bright ticks (read).
- **Limits:** Only own devices hold and deliver. Over Bluetooth no media is copied between own devices. Own devices older than this version do not sync.
- **Tested:** Automated tests (`test_sync`, `test_person`, `SyncTest`, `PersonTest`, `nearby-e2e`); not tried on real devices.
- **Entry points:** None: it runs by itself.
- **Owning files:** `linux/src/services/gd_sync*.c`, `gd_chat_sync.c`, `android/.../chat/{SyncService,SyncStore}.kt`, `android/.../nearby/{Person,PersonCard}.kt`.
- **Status:** `beta`

### Talk Live

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** Hold to talk to one person from inside their chat, with no ringing screen; the conversation stays usable.
- **Choice for each contact:** Ask (default), let in, off.
- **Limits:** Both in reach. It uses the walkie-talkie's sound and limits; the walkie-talkie switch does not matter for it.
- **Tested:** Automated tests with faked sound (`test_chat`, `WalkieTest`, `desktop/test/walkie.test.tsx`); not tried with a real microphone or a second device.
- **Entry points:** `Talk live` in a chat.
- **Owning files:** `linux/src/services/gd_walkie*.c`, `desktop/src/ui/chat/TalkStrip.tsx`, `android/.../walkie/`, `android/.../ui/chat/TalkStrip.kt`.
- **Status:** `beta`

### Remote Control

- **Area / Module:** `linux/`, `android/`, `web/`
- **Purpose:** Use one device as a remote control, trackpad, keyboard or gamepad for another without streaming its screen.
- **Controls:** The keyboard page has a trackpad, mouse buttons, Esc, Tab, arrows, F keys and Ctrl, Alt, Shift and Super that hold for the next key. The gamepad is the viewer's own (`web/pad/`), with its presets and layout editor.
- **Targets:** A Linux computer needs access to `/dev/uinput`. An Android phone takes media and volume keys; pointer, navigation and typing need its accessibility service, which the owner turns on. A notification there has `Stop`.
- **Limits:** Own devices and friends only. Held keys are released 1 s after the sender stops repeating them.
- **Tested:** Automated tests of packets, permissions and pages (`test_remote_wire`, `RemoteWireTest`, `RemoteTargetTest`, `tests/hub-remote.test.mjs`); not tried on real devices yet.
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

### Walkie-Talkie

- **Area / Module:** `linux/`, `android/`, `web/`
- **Purpose:** Talk to the people around you by holding a button: channels with up to 16 members, one speaker at a time, invitations.
- **Limits:** Off until turned on. Own devices and friends. 60 s a talk, then 1 s pause. Opus at about 24 kbit/s while all members have it, otherwise uncompressed. Voice is never stored. The microphone is open only while the button is held.
- **Tested:** Automated tests with faked sound (`test_walkie`, `test_walkie_room`, `test_voice`, `test_jitter`, `WalkieTest`, `tests/hub-walkie.test.mjs`); not tried on real devices yet.
- **Entry points:** `Channels` on the Chats page of the phone and the desktop app.
- **Owning files:** `linux/src/services/gd_walkie*.c`, `gd_voice.c`, `gd_audio_io.c`, `gd_jitter.c`, `desktop/src/shared/hub/walkie-model.js`, `android/.../walkie/`, `android/.../ui/walkie/`.
- **Status:** `beta`

### Shared Folders

- **Area / Module:** `linux/`, `android/`, `web/`
- **Purpose:** Let chosen devices browse a folder of yours and fetch files, without sending them one by one.
- **Levels:** `Download only`, `Download and upload` or `Full`, with a list of ticked devices for each folder. Taking a share away stops a transfer or deletion within 1 s.
- **Limits:** Own devices and friends. Home, settings, key folders and system folders can never be shared on Linux; links are not followed. One transfer at a time on each connection.
- **Tested:** Automated tests (`test_share`, `test_share_fs`, `FolderTest`, `tests/hub-folders.test.mjs`); not tried on real devices yet.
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

### Casting to a Browser

- **Area / Module:** `linux/`, `web/`
- **Purpose:** Play a video, song or picture of a Linux computer, or an online video, in the browser of another computer, with play, pause and seek from either side.
- **Limits:** From Linux. Own devices at once, friends after a question, five at most. Plain HTTP on the local network, so others on it can see what is cast. Services that protect their videos cannot be cast; some addresses need `yt-dlp`, installed by the owner. A firewall must allow the temporary port from the local network.
- **Tested:** Automated tests over loopback (`test_cast`, `test_cast_relay`, `tests/cast-player.test.mjs`); no real browser, second computer or online service; not tried on real devices yet.
- **Entry points:** `ghostdesk cast <name or code> <file or address>`, `ghostdesk cast stop`, `Cast` in the local hub page.
- **Owning files:** `linux/src/services/gd_cast*.c`, `linux/src/cli_cast.c`, `web/cast/`.
- **Status:** `beta`

### Casting from the Hub

- **Area / Module:** `linux/`, `web/`
- **Purpose:** Cast a file or a link from the hub page of a Linux computer to up to five devices and control it there.
- **Limits:** Own devices and friends, five at most; one cast at a time. Choosing a file needs `kdialog` or `zenity`; some links need `yt-dlp`. Plain HTTP on the local network.
- **Tested:** `tests/hub-cast.test.mjs`; not run on devices.
- **Entry points:** Local hub page `Cast`.
- **Owning files:** `desktop/src/shared/hub/cast-model.js`, `linux/src/services/gd_cast*.c`.
- **Status:** `beta`

### Casting from Android

- **Area / Module:** `android/`
- **Purpose:** Cast a video, song, picture or link from a phone to other devices and control it from the phone.
- **Limits:** Five receivers, one cast at a time. A web page is not a video: no `yt-dlp` on the phone. Protected services do not work. Plain HTTP on the local network. A direct Wi-Fi network is needed over Bluetooth.
- **Tested:** `CastRelayTest`, `CastClockTest`; not run on devices.
- **Entry points:** Device menu `Cast`, the cast screen, Android Share menu.
- **Owning files:** `android/.../cast/`, `android/.../ui/cast/{CastScreen,CastBar}.kt`, `android/.../ui/share/ShareTargetDialog.kt`.
- **Status:** `beta`

### Android Cast Player

- **Area / Module:** `android/`
- **Purpose:** Play what another device casts, in the app itself, with play, pause and seek from either side.
- **Limits:** Own devices start without a question, friends are asked. Formats the device cannot decode end with a notice. From the background it may only show a notification with `Play`.
- **Tested:** No automated test; not run on devices.
- **Entry points:** A cast from another device.
- **Owning files:** `android/.../ui/cast/{PlayerActivity,PlayerControls}.kt`, `android/.../cast/CastArrival.kt`.
- **Status:** `beta`

### Android TV

- **Area / Module:** `android/`, `linux/`, `web/`
- **Purpose:** Run Lightsout on a television as a place to cast to, with a start screen made for it.
- **Limits:** The same app and package, installed by hand. The start screen lists own devices and friends; strangers have no row on it. `Paste to clipboard`, sharing from the TV, the Bluetooth controller and `Receive in the background` (always on) are hidden.
- **Tested:** `test_mdns_browse` (`form=tv`); not run on devices.
- **Entry points:** The TV launcher.
- **Owning files:** `android/.../tv/`, `android/.../ui/tv/`, `android/app/src/main/AndroidManifest.xml`.
- **Status:** `beta`

### TV Remote Navigation

- **Area / Module:** `android/`
- **Purpose:** Use every screen with the remote of a television, including the viewer and the player.
- **Limits:** Some controls keep the system focus mark. The viewer pointer moved with arrows has not been tried against the page. Holding Back to leave the remote screen may not work on Android 16.
- **Tested:** No automated test; not run on devices.
- **Entry points:** A TV remote.
- **Owning files:** `android/.../theme/Focus.kt`, `android/.../ui/viewer/ViewerTvKeys.kt`, `android/.../ui/remote/RemoteScreen.kt`.
- **Status:** `beta`

### Folder Playing on TV

- **Area / Module:** `android/`, `linux/`
- **Purpose:** Play a video, song or picture of a shared folder on the television: the sharing device casts it there.
- **Limits:** Needs a ticked share; refused over Bluetooth and while the sharing device casts something else. Both devices need 2.2.0. A changed share ends the cast.
- **Tested:** `test_share`, `FolderTest`; not run on devices.
- **Entry points:** `Play` in a shared folder on a TV.
- **Owning files:** `linux/src/services/gd_share_serve.c`, `android/.../folders/{FolderHost,FolderVisit}.kt`, `android/.../cast/CastHub.kt`.
- **Status:** `beta`

### View Screen

- **Area / Module:** `linux/`, `android/`, `desktop/`
- **Purpose:** See what is on another device's screen right now, as one PNG at its full pixel size, without opening a live view.
- **Limits:** Own devices are let in, a friend is asked every time, strangers are refused. Not over Bluetooth. A phone needs Android 11 and Lightsout's accessibility service; a computer needs a saved screen permission and `libpng16`. A locked device gives none, protected windows stay black, and a friend never gets a picture of Lightsout on a phone. At most 32 MiB and 15 s. The owner sees a notification after each picture. It stays in memory unless saved or shared. Both devices need 2.3.0.
- **Tested:** `test_png`, `test_host_still`, `test_screen`, `ScreenServiceTest`, `desktop/test/picture.test.tsx`; `ScreenPictureTest` on an emulator; a Pixel 5 took a picture of a KDE computer.
- **Entry points:** `View screen` in the device menu of the Android app and the desktop app.
- **Owning files:** `linux/src/services/gd_screen*.c`, `linux/src/host/tr_host_still.c`, `linux/src/util/gd_png.c`, `android/.../screen/`, `android/.../ui/screen/`, `desktop/src/ui/screen/`.
- **Status:** `beta`

### Desktop App

- **Area / Module:** `desktop/`, `linux/`
- **Purpose:** The single desktop UI for Lightsout on Linux: devices, online non-nearby Tailscale peers (`GET /api/peers`, `PeerPage`, `Asleep` deduplication), 3-dots **Copy remote desktop URL** (with token attached, copied inside Electron main process), remote, chat, folders, sound, casting, walkie-talkie, `View screen`, the direct link, account and updates.
- **Limits:** Separate package `ghostdesk-desktop` (about 90 MB, Electron) needing `ghostdesk` of the same version. Watching a computer's screen live opens the browser. Pure hub JS models live in `desktop/src/shared/hub/`; `web/hub/` and the Cairo panel are retired in 2.4.0.
- **Security:** Only Electron's main process reads the local key and grant tokens (never passed to renderer state). `/api/hub/*` requires loopback + `X-GhostDesk-Local` key, `Host` `127.0.0.1`/`localhost`, and same `Origin` on `POST`.
- **Tested:** `bun test` in `desktop/`, `desktop-shots`, `desktop-start`, `desktop-deb`, and `test_host_hub`.
- **Entry points:** `Lightsout` in the app menu, the tray, `ghostdesk panel`.
- **Owning files:** `desktop/`, `desktop/src/shared/hub/`, `linux/src/host/tr_host_hub.c`, `linux/src/cli_desktop.c`, `linux/packaging/deb/build-desktop-deb.sh`.
- **Status:** `beta`
