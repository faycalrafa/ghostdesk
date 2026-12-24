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
| Game Presets & Live Data Saver | `linux/`, `windows/`, `web/` | Balance sharpness, frame rate, and bandwidth (`720p60`, `720p30`, `native`, `saver`), resizing live on Linux without reconnecting. | Web viewer panel, `POST /api/sessions/<id>/stream` | `active` |
| Remote Screen Lock & PAM Unlock | `linux/`, `web/` | Power down/wake the physical monitor and unlock a locked KDE/Linux session safely from the viewer. | `ghostdesk screen`, `POST /api/power/screen`, `POST /api/session/unlock` | `active` |
| Native Hub UI & SNI System Tray | `linux/` | Provide a local Linear/Obsidian Dark control window (single-instance), IP selector, connected devices list, and tray menu. | `ghostdesk panel`, desktop launcher, SNI tray | `active` |
| Headless CLI Daemon | `linux/` | Run GhostDesk on servers or over SSH with zero GUI toolkit dependencies. | `ghostdesk-cli up`, `stop`, `status`, `code`, `qr` | `active` |
| SHA-256 Verified OTA Updates | `linux/`, `scripts/`, `.github/` | Deliver one-click, signature/checksum-verified in-app updates and icon sync without terminal prompts or root. | Hub UI Update button, `ghostdesk update`, `/api/update/*` | `active` |
| Always-Visible FPS / RTT Top Dock & Compact Menu | `web/` | Keep live connection health (`fps` and `ms` latency) visible in both expanded and collapsed viewer toolbars. On mobile/small screens, show a non-scrollable dock prioritizing Pin, FPS/ms, Mouse, and a `⋯` dropdown menu holding all remaining controls; panels open in the browser Top Layer above the video stream. | `#toolbarStats`, `.revealStats`, `#dockMoreButton`, `#dockMoreMenu` | `active` |
| Rich Touch Keyboard (`Fn` / `F*`) | `web/` | Give mobile/tablet users fast access to `F1`–`F12`, navigation keys (`Home`/`End`/`PgUp`/`PgDn`), and OS-aware shortcuts. | Keybar `Fn` and `F*` toggles | `active` |
| Hide Virtual Mouse Setting | `web/` | Let touch users hide the floating virtual mouse dock when using direct touch or a hardware mouse. | Stream panel `Virtual mouse` toggle | `active` |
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
- **Entry points:** Web/Hub session mode selector, `ghostdesk session <open|virtual|new|stop-isolated|status>`, `POST /api/session/mode`.
- **Owning files:** `linux/src/host/tr_host_session_ctrl.c`, `linux/src/session/tr_isolated_session.c`, `web/ghostdesk-ui.js`.
- **Status:** `active`

### Game Presets & Live Data Saver

- **Area / Module:** `linux/`, `windows/`, `web/`
- **Purpose:** Tune encoding bitrate, FPS, and resolution (`game_720p60`, `game_720p30`, `native`, `saver`) for gaming or metered networks; toggling Data Saver on Linux updates `maxWidth`/`maxHeight` live without tearing down the WebRTC or portal session.
- **Entry points:** Stream settings panel, `web/ghostdesk-ui.js`, `POST /api/sessions/<id>/stream`.
- **Owning files:** `linux/src/host/tr_host_sessions.c`, `linux/src/session/tr_game_presets.c`, `web/panels.js`, `web/panel-stream.js`.
- **Status:** `active`

### Remote Screen Lock & PAM Unlock

- **Area / Module:** `linux/`, `web/`
- **Purpose:** Turn the physical monitor off/on via DPMS and unlock a locked Linux desktop remotely with auth-gated, rate-limited PAM verification that zeroes password buffers via `explicit_bzero()`.
- **Entry points:** `ghostdesk screen <on|off|status>`, `POST /api/power/screen`, `POST /api/session/unlock`.
- **Owning files:** `linux/src/session/tr_kde_power.c`, `linux/src/session/tr_session_lock.c`, `web/ghostdesk-ui.js`.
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

### Always-Visible FPS / RTT Top Dock

- **Area / Module:** `web/`
- **Purpose:** Give immediate feedback on stream smoothness and network latency even when the floating stats HUD overlay is hidden or the top bar is collapsed. On mobile/small screens (`<= 720px` or coarse pointer), the dock is non-scrollable and prioritizes Pin, FPS/ms, Mouse, and a `⋯` dropdown menu (`#dockMoreMenu`) for Display, Stream & quality, Sound, Clipboard, Send file, Physical screen, Session & settings, and Host updates. All viewer panels (`dialog#panel`, `dialog#gdDialog`) open as Top Layer modals with viewport-percentage `max-height` so they never collapse or hide under the video stream in Android WebView.
- **Entry points:** `#toolbarStats` (expanded dock), `.revealStats` (collapsed pill), `#dockMoreButton`, `#dockMoreMenu`.
- **Owning files:** `web/index.html`, `web/dock-menu.js`, `web/panels.js`, `web/overlay.js`, `web/style.css`, `web/theme.css`.
- **Status:** `active`

### Rich Touch Keyboard (`Fn` / `F*`)

- **Area / Module:** `web/`
- **Purpose:** Make desktop apps and terminals usable from phones and tablets by toggling the extra key rows into `F1`–`F12` (`F*`) or navigation/editing/shortcut keys (`Fn`: `Home`, `End`, `PgUp`, `PgDn`, `Ins`, `PrtSc`, `Bksp`, `Enter`, `^C`/`^V`/`^X`/`^Z`/`^A` or `⌘`).
- **Entry points:** Bottom-row `Fn` and `F*` buttons in the touch keybar.
- **Owning files:** `web/mobile-ui.js`, `web/i18n.js`, `web/style.css`.
- **Status:** `active`

### Hide Virtual Mouse Setting

- **Area / Module:** `web/`
- **Purpose:** Free screen space on phones/tablets by allowing users to hide the floating virtual mouse dock and persist that choice locally.
- **Entry points:** Stream settings panel `Virtual mouse` (`On`/`Off`).
- **Owning files:** `web/app.js`, `web/panel-stream.js`, `web/panels.js`, `web/mobile-ui.js`.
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
- **Owning files:** `web/ghostdesk-ui.js`, `linux/src/util/tr_diag.c`.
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
