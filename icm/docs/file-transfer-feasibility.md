# File Transfer Feasibility Study

Analysis of options for moving files between a client device (web browser or Android app) and a
GhostDesk host—covering **drag-and-drop into an open folder**, **remote-to-local file copy or
drag-out**, and **"connected hard drive" desktop-to-desktop transfers**.

## 1. Current Capabilities (GhostDesk v1.3.0)

| Direction | Mechanism | Status |
|---|---|---|
| Client → Host (folder/desktop) | Drag-and-drop onto viewer canvas (`POST /api/files/upload` + `tr_drop_target_probe`) | Works today on Windows and Linux/Hyprland. On KDE Plasma Wayland, falls back to `~/Downloads`. |
| Client → Host (manual picker) | **Send file** button in the top dock (`#sendFileButton`, multi-select) | Works today on all platforms including mobile browsers and Android WebView (`onShowFileChooser`). |
| Client → Host (clipboard image) | Paste event (`Ctrl+V`) or **Clipboard** button → **Paste image** (`POST /api/clipboard/image`) | Works today on Wayland (`wl-copy`), supporting `image/png`, `image/jpeg`, `image/webp`. |
| Host → Client (text) | Host clipboard monitor thread (`0x12` binary frame) + `GET /api/clipboard` | Works today on Linux Wayland (`wl-paste`), excluding password manager entries (`x-kde-passwordManagerHint`). |
| Host → Client (files) | Host copies file (`text/uri-list`) → monitor broadcasts `0x13` frame with tokenized download URL (`GET /api/files/download?token=...`) | Works today for regular readable files under `$HOME` (up to 32 active tokens). |
| Android Share Sheet → Host | `ACTION_SEND` / `ACTION_SEND_MULTIPLE` intent receiver in `MainActivity` | Uploads directly to a saved host's `~/Downloads` via `POST /api/files/upload`. |

## 2. Drag-and-Drop Local → Remote Into an Open Folder

- **Windows**: UI Automation identifies the Explorer window under `(x, y)` and extracts its folder path so uploaded files land directly in that directory.
- **Linux / Hyprland**: `tr_drop_target_hypr.c` queries `hyprctl` for window geometry/title and attempts `wl_data_device` drag-and-drop or `text/uri-list` + `Ctrl+V`.
- **Gap on KDE Plasma Wayland (KWin 6.x)**: KWin restricts arbitrary clients from reading other windows' geometry/titles over standard Wayland protocols, so `tr_drop_target_probe()` falls back to `Downloads`.
- **Feasible fix on KDE Plasma Wayland**: Probe Dolphin over user-session D-Bus (`org.kde.dolphin-*` / KWin scripting) to map `(x, y)` to the open folder URL, then save directly or stage + write `text/uri-list` + inject `Ctrl+V` via the pooled RemoteDesktop portal/EIS session. Effort: medium (1–2 days), no root required.

## 3. Drag-and-Drop Remote → Local (Dragging Out of the Stream)

Web browsers cannot initiate an outbound OS drag-and-drop operation carrying arbitrary remote files from inside a `<video>` element (Chrome-only `DownloadURL` is single-file, non-standard, and unsupported on Firefox/Safari/mobile). Best web-compatible options:

1. **Host `Ctrl+C` → Client Download Toast (shipped)**: Pressing `Ctrl+C` on a file in the remote file manager registers an ephemeral token under `$HOME` and pushes a `0x13` frame; the viewer shows a one-click Download toast backed by `GET /api/files/download?token=...`.
2. **Remote File Browser Drawer (planned)**: A slide-out drawer listing `$HOME` / `~/Desktop` / `~/Downloads` with multi-select upload/download across desktop web, mobile web, and Android.

## 4. "Like a Connected Hard Drive" (Desktop-to-Desktop)

| Option | Pros | Cons | Effort |
|---|---|---|---|
| **Taildrive (`tailscale drive`) / WebDAV share** | Native Finder/Explorer/Dolphin mount, copy/paste, drag-and-drop, reuses Tailscale ACLs | Requires one-time mount per client | Low–Medium |
| **SFTP / SSHFS mount** | Encrypted, POSIX permissions/symlinks, mature | Needs SSH + client FUSE/WinFsp driver | Low (docs) / High (turnkey) |
| **Native OS drag promises** (`IDataObject` / `wl_data_source` / `NSFilePromiseProvider`) | Closest to literal drag-across-windows | Separate native backends and sandbox friction per OS | High |

## 5. Recommendation Matrix

| Approach | Effort | UX Fidelity | Platform Support | Security Model |
|---|---|---|---|---|
| **Web DnD + Send file picker** (shipped) | Low | Good (client → host) | All desktop & mobile browsers | Scoped upload handler, path sanitization |
| **Host `Ctrl+C` → Download toast** (shipped) | Low | Good (host → client) | Linux Wayland (extendable) | Regular files under `$HOME`, ephemeral token, password-manager skip |
| **KDE Dolphin D-Bus drop probe** | Medium | Great (into open folder) | Linux KDE Plasma Wayland | User session D-Bus only, no root |
| **Remote File Browser drawer** | Medium | Great (browse/manage) | All web & Android clients | Authenticated `/api/files/*`, confined root allowlist |
| **Taildrive / WebDAV mount** | Low–Med | Excellent ("hard drive") | Windows, Linux (+ Files apps) | Tailscale ACLs / GhostDesk auth |
| **Native OS drag promises** | High | Seamless drag-out | Separate native apps per OS | OS sandbox + host auth |
