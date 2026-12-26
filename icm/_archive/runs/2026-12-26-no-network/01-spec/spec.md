# Specification — Devices without a shared network (2.1.0)

Status: approved 2026-12-26 by Faycal Rafa

## Goal

Let two GhostDesk devices (Linux and Android) find and communicate with each other without a common Wi-Fi network and without Tailscale. Bluetooth LE discovery + L2CAP CoC with mutual TLS carries small traffic (pairing, friends, chat, remote/gamepad, Opus-only walkie-talkie, file sends ≤ 1 MiB, folder listing). For larger traffic (files > 1 MiB, folder transfers/mutations, speaker/mic/camera, cast, screen streaming), one device opens a temporary direct Wi-Fi hotspot (`nmcli` on Linux, `LocalOnlyHotspot` / `WifiNetworkSpecifier` on Android) as a `DIRECT` route while keeping GhostDesk's existing keys, accounts, friends, and service permissions unchanged.

## Requirements & Contracts (B1–B6)

### B1 — BLE Advertisement
- Service UUID: `000b8e9e-40eb-476e-93cd-23d27e4d3d17`
- 10-byte service data: `[1 version=1][2 PSM big-endian][1 flags][6 hint]`
- Flags: `0x01` desktop, `0x02` open to strangers (`who == everyone`), `0x04` can host Wi-Fi hotspot
- Hint: first 6 bytes of `HMAC-SHA-256(key = HKDF-SHA-256(ikm = account_secret_utf8_bytes, salt = "", info = "ghostdesk-ble-v1", len = 32), msg = big_endian_uint64(unix_seconds / 3600))`; without an account, 6 random bytes rotated each hour.
- Device name and id are never broadcast in clear text; they are exchanged only inside TLS.

### B2 — BLE L2CAP Connection
- L2CAP LE CoC (`AF_BLUETOOTH=31`, `BTPROTO_L2CAP=0`, `SOCK_STREAM`, `BT_SECURITY_LOW`, `BT_RCVMTU=4096`), mutual-TLS (`tr_nearby_tls` / `NearbyIdentity`) on top with no OS Bluetooth pairing dialog.
- Caller connects when hint matches `hour - 1`, `hour`, or `hour + 1`, OR when the owner has the device list open and flag `0x02` is set.

### B3 — Service Transport Rules (`ANY` vs `FAST`)
- `ANY` (allowed over Bluetooth): pairing, `friend`, `chat`, `remote` (including gamepad), `walkie` (Opus only; PCM refused with `slow`), file sends ≤ 1 MiB total, `folder` `list` only.
- `FAST` (requires LAN/Direct/Tailnet; triggers `link` B4 on caller, refused with `slow` on receiver over Bluetooth): files > 1 MiB total, `folder` `get`/`put`/`mkdir`/`delete`/`rename`, `av` (speaker/mic/camera), `cast`.
- Screen access (`connect` / access grants): refused with `unavailable` over Bluetooth (grants are bound to IP).
- Bluetooth channel limits: queue cap 64 KiB (vs 4 MiB), file chunks 4 KiB (vs 256 KiB), max 1 Bluetooth channel per `(device, service)`, max 4 concurrent Bluetooth devices.

### B4 — Direct Wi-Fi Path (service `link`)
- Service name `"link"`, allowed for `OWN` and `FRIEND` (`STRANGER` → `unpaired`).
- Raise `TR_NEARBY_SERVICES_MAX`, `GD_SERVICES_MAX`, and Android `SERVICES_MAX` from 8 to 12.
- Asker opens `link` with `{"op":"wifi","can":["host","join"]}`.
- Receiver answers `accept` with `{"role":"host","ssid","pass","port"}` (hosting) or `{"role":"join"}` (asker then sends `{"t":"net","ssid","pass","port"}`).
- Role precedence: desktop hosts before phone; between two desktops, the one not actively using Wi-Fi hosts.
- `ssid`: `"GhostDesk-"` + 4 random alphanumeric chars; `pass`: 16 random ASCII alphanumeric chars (never on CLI argv or in logs).
- Once TLS on `port` (7445) over the hotspot verifies the peer `id`, sends `{"t":"up"}`; failure sends `{"t":"fail","why":"busy"|"denied"|"radio"|"timeout"}` (30 s timeout).
- Hotspot tears down 60 s after the last `FAST` transfer/folder/screen session on the `direct` route ends, or when the `link` channel closes.

### B5 — Losing Active Wi-Fi Prompt
- A desktop with one Wi-Fi card currently connected asks its owner via a service prompt (`"To reach <name>, this computer leaves its Wi-Fi for a while."`) before hosting. Wired desktops or desktops with idle Wi-Fi host silently.

### B6 — Route Priority
- Priority order: `LAN` (0) → `DIRECT` (1) → `TAILNET` (2) → `BLUETOOTH` (3).
- Card badges: `"Bluetooth"`, `"Direct Wi-Fi"`, nothing for LAN (keep existing Tailscale indicator).

## Edge cases
- Bluetooth hardware absent or BlueZ unavailable: report unavailable and keep LAN/Tailscale unchanged.
- Bluetooth powered off: never power it on automatically; expose `off` state and explicit `"Turn on Bluetooth"` action.
- Android < 10 (API < 29): hide/disable L2CAP CoC cleanly without crashing.
- Bluetooth HID controller connected on Android: pause BLE scanning while keeping advertising on.
- Desktop without hotspot AP capability: cannot host, may still join a phone's `LocalOnlyHotspot`.
- Crash while desktop is hosting or joining: next startup reads `~/.config/ghostdesk/link-restore.json`, removes temporary profiles, and restores the prior connection.
- Rotating phone Bluetooth MAC addresses: enforce a shared stranger strike bucket (10 strikes in 10 minutes blocks unpaired Bluetooth for 10 minutes).
- Walkie-talkie over Bluetooth with a non-Opus peer: refuse with `slow`.

## Out of scope
- Windows Bluetooth/hotspot implementation (Windows CI/release paused by owner request).
- Live Pixel 5 physical hardware throughput/discovery verification (deferred to the single end-to-end checklist after `2.2.0`).
- Casting UI / Android cast / Android TV (deferred to `2.2.0`).
- Tagging `v2.1.0` or `v2.0.0` in this run.

## Affected layers
`linux/src/nearby/`, `linux/src/services/`, `linux/src/util/`, `linux/src/panel/`, `linux/tests/`, `android/.../nearby/`, `android/.../ui/`, `android/.../data/`, `android/.../walkie/`, `android/.../folders/`, `android/.../av/`, `android/app/src/main/AndroidManifest.xml`, `web/hub/`, `web/i18n/`, `tests/`, `.blocks/`, `site/`, `icm/docs/`.

## Acceptance
- Slices `N1`–`N9` each pass their targeted builds/tests and stay ≤ 500 lines per source file (no new cap exceptions).
- Full `04-verify` suites (Web JS, TailRTC, Linux full + headless GUI-free + CTest + `.deb`, Android unit tests + lint + R8) and ICM checks (`links.py`, `check_caps.py`, `check_icm.py --require-clean-specs`) exit `0`.
- Pushed cleanly to `main` with GitHub Actions CI green (`windows-x64` skipped).
