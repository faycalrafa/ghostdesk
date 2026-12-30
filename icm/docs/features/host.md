# Features: host, viewer, apps and site

Part of the [feature catalog](../features.md), which holds the summary table.

### P2P Desktop & Audio Streaming

- **Area / Module:** `tailrtc/`, `shared/`, `linux/`, `windows/`, `web/`
- **Purpose:** Stream video, remote audio (Opus), mouse/touch/keyboard input, and binary control data directly between peers over WebRTC DTLS/SRTP/SCTP without an account with anybody or telemetry; a relay carries it only when no direct way exists, and cannot read it.
- **Entry points:** Web viewer canvas, `POST /api/offer`, WebRTC data channel.
- **Owning files:** `tailrtc/src/tailrtc.c`, `shared/TailOpus.c`, `linux/src/host/tr_host_media.c`, `web/session.js`, `web/codec.js`.
- **Status:** `active`

### Direct Network & Tailscale Access

- **Area / Module:** `linux/`, `windows/`, `web/`
- **Purpose:** Allow secure remote access over Tailscale Serve HTTPS (`7443`) or direct LAN/VPN (`7442`/`7444`) with a short session token. When `tailscale serve` is unavailable, `tr_host_access_grant()` falls back to an IP-bound 64-hex token on a temporary direct HTTP listener (`http://<peer-ip>:<port>/t/<token>`), handled identically on Android (`NearbyAccess.kt`). Each computer's 3-dots menu on Android and Desktop includes **Copy remote desktop URL** (with `/t/<token>` attached; marked `EXTRA_IS_SENSITIVE` on Android 13+, copied in Electron main process on Desktop).
- **Direct link:** `Let browsers in with a link` is on by default on computers since 3.2.0, also with Tailscale. Until the owner has chosen it, only private and Tailscale addresses are let in.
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
- **Purpose:** Fetch `latest.json` from GitHub Releases, verify SHA-256 checksums, atomically activate `~/.local/share/ghostdesk/ota/current`, sync user-space icons, bring the desktop app of the same version (its packaged `boot.cjs` loads it; an app older than 3.2.0 needs one install of its `.deb`; a line in the app says when the two differ), and cleanly restart without requiring `sudo` or a terminal.
- **Entry points:** Hub UI Update button, `ghostdesk update [--check]`, `POST /api/update/install`.
- **Tested:** `desktop/test/boot.test.ts` and a packaged start against fake update folders; a real update of the desktop app has not run.
- **Owning files:** `linux/src/host/tr_ota.c`, `linux/src/host/tr_update.c`, `desktop/src/main/{boot,pick}.ts`, `.github/workflows/release.yml`.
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
- **Purpose:** Give Android users a matte monochrome Material 3 hub that finds computers by itself or adds them by a pasted link or address, keeps one card for each computer and opens its fastest address, holds chat, calls, walkie-talkie, shared folders, remote control, sound and camera screens, shares files and text with background progress, shows logs, installs APK updates from GitHub Releases, and opens a fullscreen viewer with clipboard bridging and downloads.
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
- **Entry points:** Planned slide-out drawer (see [`file-transfer-feasibility.md`](../file-transfer-feasibility.md)).
- **Owning files:** TBD (`linux/src/host/tr_host_transfer.c`, `web/`).
- **Status:** `planned`

### KDE Dolphin D-Bus Drop Probe

- **Area / Module:** `linux/`
- **Purpose:** Resolve the open Dolphin folder path under the cursor on KDE Plasma Wayland so dragged files drop directly into that directory instead of falling back to `~/Downloads`.
- **Entry points:** `tr_drop_target_probe()` (see [`file-transfer-feasibility.md`](../file-transfer-feasibility.md)).
- **Owning files:** TBD (`linux/src/tr_drop_target_*.c`).
- **Status:** `planned`

### Desktop App

- **Area / Module:** `desktop/`, `linux/`
- **Purpose:** The single desktop UI for Lightsout on Linux: devices, online non-nearby Tailscale peers (`GET /api/peers`, `PeerPage`, `Asleep` deduplication), 3-dots **Copy remote desktop URL** (with token attached, copied inside Electron main process), remote, chat, folders, sound, casting, walkie-talkie, `View screen`, calls, live screen, the node, Over the internet, QR codes, the direct link, account and updates.
- **Limits:** Separate package `ghostdesk-desktop` (about 90 MB, Electron) needing `ghostdesk` of the same version. Watching a computer's screen outside a call opens the browser. Pure hub JS models live in `desktop/src/shared/hub/`; `web/hub/` and the Cairo panel are retired in 2.4.0.
- **Security:** Only Electron's main process reads the local key and grant tokens (never passed to renderer state). `/api/hub/*` requires loopback + `X-GhostDesk-Local` key, `Host` `127.0.0.1`/`localhost`, and same `Origin` on `POST`.
- **Tested:** `bun test` in `desktop/`, `desktop-shots`, `desktop-start`, `desktop-deb`, and `test_host_hub`.
- **Entry points:** `Lightsout` in the app menu, the tray, `ghostdesk panel`.
- **Owning files:** `desktop/`, `desktop/src/shared/hub/`, `linux/src/host/tr_host_hub.c`, `linux/src/cli_desktop.c`, `linux/packaging/deb/build-desktop-deb.sh`.
- **Status:** `beta`
