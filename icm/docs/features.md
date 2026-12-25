# Feature catalog

Canonical inventory of every user-facing and system feature in GhostDesk and its purpose.
Governed by [`icm/_rules/12-feature-catalog.md`](../_rules/12-feature-catalog.md).

Update this file in the same change whenever a feature is added, changed, renamed, or removed.

## Summary table

| Feature | Area / Module | Purpose | Entry points | Status |
|---|---|---|---|---|
| P2P Desktop & Audio Streaming | `tailrtc/`, `shared/`, `linux/`, `windows/`, `web/` | Low-latency encrypted peer-to-peer screen, input, and audio streaming without central relay servers. | Web viewer, `POST /api/offer` | `active` |
| Direct Network & Tailscale Access | `linux/`, `windows/`, `web/` | Connect over private Tailscale HTTPS or local LAN/VPN with a masked pairing code and QR code (automatically printed in the terminal on `status` and `up`). | Hub UI, `ghostdesk up`, `ghostdesk status [--no-qr]`, `ghostdesk code`, `ghostdesk qr`, `/T/<code>` | `active` |
| Single Combined Portal Authorization | `linux/` | Authorize physical + virtual Wayland capture and input in a single persistent consent flow without repeated popups. | `ghostdesk authorize`, pooled portal session | `active` |
| Session Modes & Screen-Off Privacy | `linux/`, `web/` | Switch between active physical desktop, screen-off virtual display, or isolated headless Wayland session. | Web/Hub UI, `ghostdesk session`, `POST /api/session/mode` | `active` |
| Quality Setting | `linux/`, `windows/`, `web/` | Choose the resolution (360p, 480p, 720p, 1080p or Native) and the refresh rate (30, 60 or Auto), or Data Saver. One saved choice, applied live where the host allows it. | Connection card, Control Center, `POST /api/sessions/<id>/stream` | `active` |
| Control Center | `web/` | One page for session, stream, input and host controls. | `#controlCenterButton`, `⋯` menu | `active` |
| Virtual Gamepad | `web/`, `android/`, `linux/` | On-screen or Bluetooth controller in the Android app, seen by the host as Xbox, PlayStation or keyboard. | `#gamepadButton`, `#gamepadLayer` | `active` |
| Remote Screen Lock & PAM Unlock | `linux/`, `web/` | Power down/wake the physical monitor and unlock a locked KDE/Linux session safely from the viewer. | `ghostdesk screen`, `POST /api/power/screen`, `POST /api/session/unlock` | `active` |
| Native Hub UI & SNI System Tray | `linux/` | Provide a local Linear/Obsidian Dark control window (single-instance), IP selector, connected devices list, and tray menu. | `ghostdesk panel`, desktop launcher, SNI tray | `active` |
| Headless CLI Daemon | `linux/` | Run GhostDesk on servers or over SSH with zero GUI toolkit dependencies. | `ghostdesk-cli up`, `stop`, `status`, `code`, `qr` | `active` |
| SHA-256 Verified OTA Updates | `linux/`, `scripts/`, `.github/` | Deliver one-click, signature/checksum-verified in-app updates and icon sync without terminal prompts or root. | Hub UI Update button, `ghostdesk update`, `/api/update/*` | `active` |
| Top Dock, Overflow Menu & Stats HUD | `web/` | Keep `fps` and `ms` visible, in the dock or in the HUD above it, with a compact dock and `⋯` menu on small or touch screens. | `#toolbar`, `#dockMoreButton`, `#statsHud`, `#revealBar` | `active` |
| Rich Touch Keyboard (`Fn` / `F*`) | `web/` | Give mobile/tablet users fast access to `F1`–`F12`, navigation keys (`Home`/`End`/`PgUp`/`PgDn`), and OS-aware shortcuts. | Keybar `Fn` and `F*` toggles | `active` |
| Touch Pointer Mode (virtual mouse) | `web/` | Choose mouse buttons, trackpad without buttons, or direct touch. | Control Center `Input`, dock `Mouse` button | `active` |
| Bidirectional Clipboard & Image Paste | `linux/`, `web/`, `android/` | Sync clipboard text between host and client (skipping password-manager items) and paste images directly to host. | `#clipboardButton`, `POST/GET /api/clipboard`, `/api/clipboard/image`, `0x12`/`0x15` frames | `active` |
| File Send, Drag-and-Drop & Host Download | `linux/`, `web/`, `android/` | Send files via drag-and-drop, picker, or Android Share Sheet, and download files copied on the Linux host. | `#sendFileButton`, `POST /api/files/upload`, `GET /api/files/download`, `0x13` frame | `active` |
| Wake-on-LAN & mDNS Discovery | `linux/`, `windows/` | Discover nearby hosts on LAN and wake sleeping cached peers directly or via an online relay peer. | `POST /api/wake`, mDNS `_ghostdesk._tcp.local` | `active` |
| Native Android Companion App | `android/` | Pair hosts via QR scan, save multiple computers, share files/text with background progress notifications, paste clipboard directly from the Hub, monitor in-app logs, and install APK OTA updates. | `MainActivity`, `HubScreen`, `QrScannerScreen`, `SettingsSheet`, `LogsScreen`, `ViewerActivity`, `FileTransferService`, `ApkUpdater` | `active` |
| One-Line Linux Installer | `install.sh`, `.github/` | Stop/remove any existing GhostDesk install, download the latest verified `.deb`, install, start the user service, and run `ghostdesk authorize` in one command. | `install.sh` (GitHub Release asset) | `active` |
| GitHub Pages Landing Site | `site/`, `.github/` | Present GhostDesk online with a copyable `install.sh` command and dynamic latest-release download cards using Tailwind CSS and Font Awesome. | `site/index.html`, `.github/workflows/pages.yml` | `active` |
| Issue Info Diagnostics | `linux/`, `web/` | Surface a clean redacted diagnostics popup for troubleshooting without exposing secrets or raw passwords. | Web/Hub `Issue Info` button | `active` |
| Windows Host & Control Panel | `windows/` | Native Win32/Direct2D host, virtual display, UIA drop probing, and control panel matching Linear/Obsidian Dark styling. | Windows executable & installer | `active` |
| Remote File Browser Drawer | `linux/`, `web/` | Browse and manage host directories (`$HOME`, `Desktop`, `Downloads`) directly inside the viewer. | Planned viewer drawer | `planned` |
| KDE Dolphin D-Bus Drop Probe | `linux/` | Drop dragged files directly into the open Dolphin folder under the cursor on KDE Plasma Wayland. | `tr_drop_target_probe()` | `planned` |
| Nearby Devices & Direct Sharing | `linux/`, `android/` | Find GhostDesk devices on the same Wi-Fi, wired or Tailscale network and send them files; the receiver accepts or refuses, and files of paired devices start at once. | Panel and app lists, file manager menu, Android Share menu, `ghostdesk nearby`, `ghostdesk send` | `beta` |

## Feature details

### P2P Desktop & Audio Streaming

- **Area / Module:** `tailrtc/`, `shared/`, `linux/`, `windows/`, `web/`
- **Purpose:** Stream video, remote audio (Opus), mouse/touch/keyboard input, and binary control data directly between peers over WebRTC DTLS/SRTP/SCTP with zero relay account or telemetry.
- **Entry points:** Web viewer canvas, `POST /api/offer`, WebRTC data channel.
- **Owning files:** `tailrtc/src/tailrtc.c`, `shared/TailOpus.c`, `linux/src/host/tr_host_media.c`, `web/session.js`, `web/codec.js`.
- **Status:** `active`

### Direct Network & Tailscale Access

- **Area / Module:** `linux/`, `windows/`, `web/`
- **Purpose:** Allow secure remote access over Tailscale Serve HTTPS (`7443`) or direct LAN/VPN (`7442`/`7444`) with a short session token and QR code pairing. Running `ghostdesk up` or `ghostdesk status` (unless `--no-qr` is passed, or non-TTY foreground `up`) automatically prints a high-contrast black-on-white Unicode terminal QR code preferring the VPN-first Direct Network `/T/<code>` URL (`HTTP://...` compact alphanumeric encoding) over loopback.
- **Entry points:** Hub UI Direct Network card, `ghostdesk up [--no-qr]`, `ghostdesk status [--no-qr]`, `ghostdesk code`, `ghostdesk qr`, `/T/<code>` and `POST /api/auth`.
- **Owning files:** `linux/src/host/tr_host_http.c`, `linux/src/cli_commands.c`, `linux/src/cli_qr.c`, `linux/src/tr_tailscale.c`, `web/api.js`.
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
- **Entry points:** `#gamepadButton`, `#gamepadMenu`, `#gamepadLayer`; data channel messages `0x20` connect, `0x21` state, `0x22` disconnect; `gamepad` in `GET /api/status`.
- **Owning files:** `web/gamepad*.js`, `web/gamepad.css`, `linux/src/input/tr_gamepad.c`, `linux/src/host/tr_host_media.c`, `linux/packaging/60-ghostdesk-uinput.rules`, `android/.../ui/viewer/ViewerClipboardBridge.kt`, `ViewerController.kt`, `ControllerState.kt`, `ViewerHaptics.kt`.
- **Status:** `active`

### Remote Screen Lock & PAM Unlock

- **Area / Module:** `linux/`, `web/`
- **Purpose:** Turn the physical monitor off/on via DPMS and unlock a locked Linux desktop remotely with auth-gated, rate-limited PAM verification that zeroes password buffers via `explicit_bzero()`.
- **Entry points:** `ghostdesk screen <on|off|status>`, `POST /api/power/screen`, `POST /api/session/unlock`.
- **Owning files:** `linux/src/session/tr_kde_power.c`, `linux/src/session/tr_session_lock.c`, `web/session-controls.js`.
- **Status:** `active`

### Native Hub UI & SNI System Tray

- **Area / Module:** `linux/`
- **Purpose:** Provide a matte Linear/Obsidian Dark desktop control window (single-instance via `flock`), VPN-first IP selector, live connected devices list with local Disconnect, and a pure-C11 `sd-bus` SNI system tray icon.
- **Entry points:** `ghostdesk panel`, `linux/packaging/ghostdesk.desktop`, SNI tray menu.
- **Owning files:** `linux/src/panel/*.c`, `linux/src/tray/tr_tray_sni.c`.
- **Status:** `active`

### Headless CLI Daemon

- **Area / Module:** `linux/`
- **Purpose:** Offer a lightweight server/SSH binary (`ghostdesk-cli`) compiled with `-DGHOSTDESK_ENABLE_HUB_UI=OFF` and zero GUI toolkit dependencies.
- **Entry points:** `ghostdesk-cli up|start|stop|status|code|qr|authorize|update`.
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
- **Purpose:** Advertise GhostDesk hosts on the local network (`_ghostdesk._tcp.local`) and wake sleeping cached peers via direct magic packets or an online peer relay.
- **Entry points:** `POST /api/wake`, mDNS multicast responder.
- **Owning files:** `linux/src/mdns/tr_mdns.c`, `linux/src/wol/*.c`, `windows/host/WakeOnLAN.cpp`.
- **Status:** `active`

### Native Android Companion App

- **Area / Module:** `android/`
- **Purpose:** Give Android users a matte monochrome Material 3 hub to scan pairing QR codes offline (CameraX + ZXing), save and reconnect to multiple computers in one tap, share files/text from the OS share sheet or Hub 3-dots menu (`Share file`, `Paste to clipboard`) with background `dataSync` notification progress and cancellation, inspect runtime logs (`LogsScreen`), check/download/install APK OTA updates from GitHub Releases (`ApkUpdater` + `FileProvider`), view credits (`faycalrafa`), and launch a fullscreen viewer with native clipboard bridging and authenticated downloads.
- **Entry points:** App launcher (`MainActivity`), `HubScreen`, `QrScannerScreen`, `SettingsSheet`, `LogsScreen`, `ViewerActivity`, `FileTransferService`, `ACTION_SEND`/`ACTION_SEND_MULTIPLE`.
- **Owning files:** `android/app/src/main/java/com/ghostdesk/android/`.
- **Status:** `active`

### One-Line Linux Installer

- **Area / Module:** `install.sh`, `.github/`
- **Purpose:** Let Linux users install or cleanly replace GhostDesk with one copied command (`--headless`, `--no-authorize`, `--version`): stops/purges existing packages and stale OTA cache, downloads the matching `.deb` + `SHA256SUMS.txt`, verifies SHA-256, installs, enables/starts the systemd user service, runs `ghostdesk authorize` when Wayland/TTY is available, and prints `status` and `code`.
- **Entry points:** `curl -fsSL https://github.com/faycalrafa/ghostdesk/releases/latest/download/install.sh | bash`.
- **Owning files:** `install.sh`, `.github/workflows/release.yml`.
- **Status:** `active`

### GitHub Pages Landing Site

- **Area / Module:** `site/`, `.github/`
- **Purpose:** Lightweight single-page marketing and download portal styled in GhostDesk's Linear/Obsidian Dark palette using Tailwind CSS and Font Awesome CDNs, featuring copyable Full/Headless `install.sh` commands and dynamic GitHub Releases asset links.
- **Entry points:** `site/index.html`, deployed by `.github/workflows/pages.yml`.
- **Owning files:** `site/index.html`, `site/CONTEXT.md`, `.github/workflows/pages.yml`.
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
- **Purpose:** Send files to a computer or phone on the same network, including another person's, without a cable or a cloud service. Pairing is optional and saves the question.
- **Finding devices:** The panel and the app list other devices by name, type and device code. They appear and disappear by themselves. A device reachable in both ways is listed once.
- **Over Tailscale:** Works away from home, and on Wi-Fi that keeps devices apart. Files use the local network when it works, and Tailscale otherwise; `Tailscale` after the code marks a device reached only that way. A computer asks the online computers and phones of its Tailscale network who they are: about every 10 s while someone looks at the panel or runs `ghostdesk nearby`, otherwise every minute for computers and every 5 minutes for phones, to spare their battery. Android gives apps no list of Tailscale devices, so a phone asks its saved computers that have a Tailscale address, and lists other devices once they contact it.
- **Other people's devices:** A Tailscale network can hold devices of several people. They are found like any other, see this device's name and code, and can ask to send. Being on the same network gives no trust: nothing is saved without Accept, unless you paired the device.
- **Sending:** Drop files on a device in the panel, use Android's Share menu or the app's list, or run `ghostdesk send --to <name or code> <file>...`. Whatever another app shares, text too, is sent only after a tap on its target, also with a single saved computer; the dialog names up to three files. Links to files that are not another app's are refused.
- **From the file manager (Linux):** Right-click files and choose a device under `Send to GhostDesk`; in GNOME Files and Nemo it is inside `Scripts`. Every entry ends with the whole device code, since anyone can choose any name. The host keeps the list current, at most every 10 s while it keeps changing, and removes it when it stops. A file of your own under the menu's name is never replaced or removed, and a second host of the same user leaves the menu to the first one while that runs. `No devices found` opens the panel. The menu runs `ghostdesk send --notify`, which shows a notification when a send cannot start, for example because the device is gone or a folder was chosen; the host reports how a started one ends.
- **Pairing:** `Pair` beside a device in the panel or the app, or `ghostdesk nearby pair <name or code>`, from either side, over Wi-Fi or Tailscale. Either both screens show the same six digits and both owners confirm that they match, or the person who asks types the passkey of the other device and is paired at once; the other owner sees the device's name and code with `Remove`, in a notification and in the open panel or app. Without an answer in 60 s, after a refusal or a lost connection nothing is paired.
- **Passkey:** Optional, 6 to 64 characters, set, changed and removed by the owner of a device. It is never sent to the other device, stored or logged: the device keeps only a value to check it with, and each attempt over the network tests one guess. Passkeys that are one repeated character or a run such as `123456` are refused. A wrong or abandoned attempt also counts as a refused request of its address. Five in ten minutes, over all devices, pause pairing by passkey for ten minutes, and each further pause within a day of the last one is twice as long, up to 24 hours; the owner is told when one starts. A new passkey ends the pause. Changing or removing it does not remove devices already paired.
- **What pairing allows:** Files from a paired device start without asking, with name, progress and `Cancel`. Limits, the check for free space and the cleaning of names stay. It allows nothing else: no screen, input, clipboard or other access; remote control still needs the QR code. Anyone holding a paired device can send files to yours until you remove it.
- **Paired devices:** Marked `Paired` and listed first. `Nearby sharing` in the panel, the app's settings and `ghostdesk nearby` list all of them, also absent ones, and remove them (`ghostdesk nearby unpair`). Removing ends the trust on this device only. While a passkey is set, GhostDesk says that the device can pair again with it. Trust belongs to the device's key, so a reinstalled app is a new device and has to pair again.
- **Receiving:** For a device that is not paired, a prompt shows, in this order, the number of files, the device code, the total size, the sender's name in quotes and the file names. Nothing is transferred before Accept, and 60 s without an answer is a refusal. Both sides see progress and can cancel. Files go to Downloads and never replace or open anything.
- **In the background:** A computer receives whenever the GhostDesk host runs, with the panel closed too; `ghostdesk nearby` lists devices and `ghostdesk nearby accept|refuse <transfer>` answers without a screen. A phone receives while the app is open, or always with `Receive in the background`, which shows a small permanent notification.
- **Who can reach this device:** `Everyone nearby`, `Paired devices only` or `Nobody`, in the panel, the app or with `ghostdesk nearby who everyone|paired|nobody`. The setting from 1.8 is kept. A change also ends a pairing in progress that another device started and that it no longer allows. With `Paired devices only`, others can neither ask to send nor to pair, and get no name when they ask who this is; the announcement on the local network still shows it. With `Nobody` the device is hidden: it is not announced and its port is closed. It still finds others; over Tailscale it asks them with a key made for that one question, so its device code is not shown. They do see its Tailscale address.
- **Safety:** Transfers are encrypted, and each device has its own lasting key. A name proves nothing, since anyone can choose any name: only a device code that matches the one on the other person's screen shows who is asking. The panel, the app and `ghostdesk nearby` show this device's own code. A run in a name that looks like a device code is shown as `…`; a rough imitation, such as `O` for `0`, stays visible, but the real code always comes first with the word "Code". On Android, Accept, the pairing buttons and the choice of a target do nothing for 0.7 s after they appear, or while another app covers the dialog. Accepting files never gives access to the screen, input or clipboard. A computer accepts a connection from a Tailscale address only when it arrives through the network interface that holds its own Tailscale address, so a neighbour on Wi-Fi cannot use such an address. A Tailscale address that works is replaced only after it failed to answer once, so a device that passes connections on cannot put itself in between; what it would pass on stays encrypted for the real device. Repeated refused requests are blocked for ten minutes; a paired device is never blocked by its address. Of the eight connections at a time, at most three per address, the oldest one that has not said anything yet gives way to a new one, so silent strangers do not keep others out.
- **Firewall:** A firewall on the computer must allow TCP 7445 and UDP 5353 from the local network, and TCP 7445 from Tailscale. The access rules of the Tailscale network must allow port 7445 too, or the device does not appear. GhostDesk cannot tell when one blocks them. If 7445 is already in use, another free port is taken; other devices then cannot find this one by asking over Tailscale, which always uses 7445.
- **Limits:**
  - Linux and Android only, on the same Wi-Fi, wired or Tailscale network. Not over other VPNs or the open internet. Guest networks that keep devices apart need Tailscale on both.
  - Over Tailscale both devices need 1.8.0. Phones do not find other phones there. IPv6-only networks and Tailscale without a network interface (userspace mode) are not supported. A phone knows Tailscale by its two addresses, IPv4 and IPv6, so with IPv6 turned off in Tailscale it does not use it for sharing.
  - When Tailscale can connect two devices only through its relay, transfers work but are slower.
  - The file manager menu takes files, not folders or links. After a crash of the host it shows the last devices until the next start.
  - Files only, 256 per request. No folders, and an interrupted transfer starts again from the beginning.
  - Pairing needs 1.9.0 on both devices; with an older one, sending with Accept still works. At most 64 paired devices. A single device cannot be blocked; `Paired devices only` keeps all strangers out.
  - With `Paired devices only`, this device's name stays visible on the local network, because paired devices find it that way. A computer's separate announcement for remote control carries its name too.
  - Someone on the network with several addresses can cause the pause of pairing: ten minutes by number, up to 24 hours by passkey. This device can still ask others to pair.
  - A passkey set on a computer with a character that Unicode writes in two ways, such as `Ω` (Ohm sign) or `Å` (Angstrom sign), cannot be typed from a phone. The phone's passkey arithmetic does not take a constant time; measuring it over a network is not practical at this size.
  - If the connection breaks at the very last message, only one side may be paired; pair again. A paired device keeps the name it was stored under until it is removed and paired again.
  - Linux refuses a passkey with separately typed accents, and does not detect other text that Android would write differently, in some non-Latin scripts. If such a passkey fails, choose another.
  - Secrets are wiped from memory only as far as possible: not in Android's strings and numbers, nor in the receive buffer of the Linux host's local web server. Android's arithmetic does not promise constant time.
  - Before Android 12, `They match` in the notification only opens the app.
  - A transfer slower than about 0.5 KB/s can fail.
  - Someone on the network can fill the list with false devices under any name, or hold a real device's place in it. A file goes only to the device with the listed code, so compare the code before sending to a new one.
  - Protection from other apps drawing over the Android dialogs was tested with simulated touches only.
  - A phone acting as a hotspot cannot receive from the devices connected to it.
  - While the phone's viewer is open, the phone is hidden unless `Receive in the background` is on.
  - Not available on a host started with `up --direct`.
- **Tested:** Two Linux hosts, and the Android code against a Linux host, in an isolated network on one computer; there also both ways of pairing in both directions, direct files and removal. Pairing was not tried between real devices yet: its Android screens were not seen on a phone, the time a phone needs for a passkey was not measured, and the panel's sheets were checked in pictures, not with a real keyboard. On 2026-12-24 v1.7.1 on a Pixel 5 (Android 14) and a KDE computer on one Wi-Fi found each other in 2 seconds and sent a 3 MB file each way, unchanged. On 2026-12-25 a Pixel 5 and a KDE computer sent a 5 MB file each way over Tailscale, unchanged, while the computer's test host was made to block the Wi-Fi route; a refused request saved nothing. The menu was checked in the real Dolphin 26.12 in a separate test session. GNOME Files and Nemo were tested only through their script files, not in the real programs. Not tried: the phone on mobile data, a drop from Dolphin, receiving with the app closed, a second person's device, other Android versions.
- **Entry points:** Panel section and drop, file manager menu `Send to GhostDesk`, panel sheet `Nearby sharing`, app section `NEARBY` and settings, Android Share menu, notifications, `ghostdesk nearby`, `ghostdesk send`, `/api/nearby*` (local only).
- **Owning files:** `linux/src/nearby/`, `linux/src/mdns/tr_mdns_browse.c`, `linux/src/host/tr_host_nearby*.c`, `linux/src/cli_nearby*.c`, `linux/src/panel/tr_panel_nearby*.c`, `linux/src/panel/tr_panel_pairing*.c`, `linux/src/panel/tr_panel_typing.c`, `linux/src/panel/tr_panel_drop.c`, `android/app/src/main/java/com/ghostdesk/android/nearby/`, `ui/nearby/`, `ui/share/`.
- **Status:** `beta`. Next steps: [`nearby-sharing-draft.md`](nearby-sharing-draft.md).
