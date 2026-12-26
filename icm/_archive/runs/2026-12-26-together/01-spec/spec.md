# Specification — Together: one app for every device in the room (2.0.0, Revised Scope & Hardening)

Status: approved 2026-12-26 by Faycal Rafa

## Goal

Finish and harden GhostDesk `2.0.0` ("Together") from its paused post-Slice-38 state under **Owner Option B**: ship everything built through Slice 38 (ghost mascot, QR removal, service channels, friends, local hub page, chat, remote/trackpad/keyboard/gamepad, Bluetooth HID controller, walkie-talkie, shared folders, speaker/microphone/webcam, and Linux CLI cast source + browser cast player), defer unfinished Hub Cast UI, Android Cast, and Android TV (former Slices 39–43) to `2.2.0` **after** a dedicated `2.1.0` No-Shared-Network release, and fix every confirmed streaming, portal-permission, security, concurrency, and audio/network defect uncovered by the `2.0.0` audit.

## Requirements

### A. Way of working

1. **Approval gate active:** No source code is edited before the owner explicitly approves this specification and `icm/specs/02-plan/output/master-plan.md`.
2. Each slice executes in one fresh isolated subagent (`icm/_rules/01-change-pipeline.md` §4), runs only its build and the tests of the code it changed, and is committed locally once green. The full suites run once in `04-verify`.
3. One run raises the version once (`2.0.0`, already set in `VERSION`) and makes one release.
4. Physical device tests with the owner's Pixel 5 and KDE desktop stay **at the very end**: after all slices, all automated checks, and the push, and before the release tag, since a release cannot be taken back.

### B. Mascot (completed in Slices 1–6)

5. The GhostAssist ghost appears in loading, searching, empty, offline, and success screens of the viewer, the Linux panel, the local hub/cast web pages, and the Android app. It never flies around.
6. `/home/faycal/Documents/icm-template` holds the canonical mascot pack: every mood with meaning, use, timing, reduced-motion form, and animated SVG. Any new mood must be documented there first.

### C. No QR (completed in Slices 7–8)

7. Linux and Android show no QR code and scan none. The share link stays, can be copied, and opens in a browser; `ghostdesk qr` prints the share link and `--no-qr` is accepted as a no-op. Android adds computers by auto-discovery or by pasting a link/address.

### D. Friends & Service Permissions (completed in Slices 9–15)

8. "Add friend" on another person's device asks once, showing name, username, and device code. Either side can end friendship at any time.
9. Friendship never grants screen viewing, input control, file auto-accept, or folder access by itself.

| Service | My devices | Friend | Anybody else nearby |
|---|---|---|---|
| Chat | at once | at once | first message waits for `Accept` or `Block` |
| Remote, trackpad, typing, gamepad | at once | asks each time, or always when switched on for that friend | refused |
| Walkie-talkie, when on at both ends | at once | at once | refused |
| Shared folder | only devices ticked for that folder | only when ticked | refused |
| Use as speaker | at once | asks each time | refused |
| Use as microphone or webcam | asks each time | asks each time | refused |
| Cast to computer browser | at once | asks each time | refused |

### E. Shipped 2.0.0 Features (completed in Slices 16–38)

10. **Chat:** two-device text chat with delivered marks, persistent history, unread counts, and notifications.
11. **Remote & Gamepad:** remote media/navigation keys, trackpad, keyboard, and virtual Xbox/PlayStation gamepad without screen streaming (Linux `/dev/uinput`; Android media/volume + opt-in AccessibilityService).
12. **Bluetooth HID:** Android 9+ phones can act as a standard Bluetooth HID remote, keyboard, mouse, and gamepad (`GhostDesk Remote`) for any computer, phone, or TV without GhostDesk installed there.
13. **Walkie-talkie:** opt-in multi-device push-to-talk channel (up to 16 peers, one speaker at a time, max 60 s transmit, matte olive military-stencil theme, member invites).
14. **Shared folders:** per-folder device allowlist with three access levels (`Download only`, `Download and upload`, `Full`).
15. **Speaker, microphone, webcam:** stream audio to another device's speaker; use an Android phone as a Linux microphone or PipeWire/`v4l2loopback` webcam with an active privacy indicator.
16. **Linux CLI Cast & Browser Player:** `ghostdesk cast <device> <file-or-url>` and `ghostdesk cast stop` relay local media, HTTP(S)/HLS streams, or owner-installed `yt-dlp` streams from Linux to up to 5 desktop browser receivers (`/c/<token>/`) with synchronized clock control. (Hub cast tab, Android cast source/player, and Android TV are deferred to `2.2.0`.)

### F. Repairs before the release (slices 39 to 55)

17. **Steady picture on the LAN.** The viewer always keeps a small buffer (20 ms on a LAN, more after lost frames). Keyframes are sent in small steps on a LAN too. On the same Wi-Fi the picture takes the local way, also when the computer was opened by its Tailscale address. "Slow connection" appears only for loss or a long ping; a device that is too slow gets "This device cannot keep up with the picture". The path is shown by name. Measuring and shortening the delay further is later work, as the owner said.
18. **One KDE permission.** The host always runs as `app-ghostdesk.service`, however it is started: panel, terminal, update, login. Permission is asked by that service. A failed attempt never deletes the stored permission, and after "no" no second window follows. The installer asks before it approves in advance, and says how to undo it.
19. **One card for one computer.** All addresses of a computer are in one entry, no token is lost, and an address gets only its own token. A tap opens the local address when it answers within 1.2 s, else the fastest other one. The host tells its nearby id only to callers that are signed in.
20. **Android safety.** Access tokens are in no backup and no device transfer. A foreground service has only the types in use now. The webcam picture is upright in every position of the phone, at 1280×720 or 640×480.
21. **Short, honest connections.** A chat connection closes after 15 s without a message and opens again by itself; no message waits because of it. "Transferring files" is shown only while files are transferred.
22. **Clear voice.** Playing and recording follow a clock that does not drift: under 40 ms in a minute. At most 240 ms of sound wait to be sent. Sound is Opus with about 24 kbit/s when all in the channel have it, else uncompressed.
23. **Nothing waits for a disk or a camera.** A slow folder or a large deletion of one device holds up no other device and no page. A share taken away stops within 1 s.
24. **A cast in a background tab goes on** for up to 90 s without a sign of the tab; a closed tab ends at once.
25. **Checks run by themselves.** CI also builds and tests Android (with lint and R8) and TailRTC, and runs the Windows tests.

### G. What comes next (planned now, built later)

26. `icm/docs/no-network-plan.md`: 2.1.0, Bluetooth for small things and a direct Wi-Fi network for large ones.
27. `icm/docs/cast-and-tv-plan.md`: 2.2.0, casting from the hub and Android, and Android TV.

## Edge cases

- **Update from 1.10 while running:** the old service starts the new one and ends; without systemd everything starts as before.
- **Tailscale off, slow or relayed:** no LAN path is assumed; the viewer connects as in 1.10.
- **A LAN address now belongs to another computer:** its id differs, so it is not opened, and no other token is sent to it.
- **A member without Opus joins or leaves:** the channel changes to uncompressed sound and back, without a break in the talk.
- **A chat message in the moment of closing:** it goes out over a new connection.
- **A share taken away during a transfer or deletion:** both end with `permission`.
- **Phone turned during a video call:** the picture stays upright, with black bars at the sides.
- **KDE without flatpak, GNOME, or no terminal:** no question, and the normal permission window once.

## Out of scope for 2.0.0

- Hub browser cast controller tab, Android cast source, Android cast receiver/player, and Android TV layout/remote navigation (former Slices 39–43 — deferred to `2.2.0`, **after** `2.1.0` No-Shared-Network).
- Implementing `2.1.0` No-Shared-Network code in this `2.0.0` run (planned in full detail now; executed in the `2.1.0` run immediately following `2.0.0` release).
- Integrating Sunshine's C++ host or `moonlight-web-stream`'s Rust proxy, KMS/DRM root capture, two-way full-duplex voice calls, Windows nearby/WebView2 rewrite, iOS/macOS, and Telegram crash-alert bot.

## Affected layers

TailRTC UDP pacer/playout (`tailrtc/`), Linux Wayland portal/systemd packaging/host HTTP/nearby services (`linux/`, `install.sh`), web viewer & cast player (`web/`), Android data/hub/nearby/chat/walkie/AV (`android/`), CI workflows (`.github/workflows/ci.yml`), docs/catalog/site (`icm/docs/`, `site/`, `README.md`), and `/home/faycal/Documents/icm-template` (already edited in Slices 2–3).

## Acceptance

- Every slice's own build and targeted test command passes; `04-verify` runs all suites in `icm/_rules/11-stack-adapters.md` once (Web unit + smoke, Linux full + headless + isolated mDNS + `.deb`, TailRTC tests, Windows build/tests on CI, Android unit + lint + debug/release APK, `links.py`, `check_caps.py`, `check_icm.py`).
- `flatpak permissions` / `systemctl --user status app-ghostdesk.service` on the KDE host confirms one `app-ghostdesk.service` identity and zero recurring portal popups across daemon restarts.
- At the very end, before the tag: the list "With the Pixel 5 and this computer" in the master plan passes on Wi-Fi, on Tailscale and on 4G. Its first test compares the picture of 1.10.0 with 2.0.0 and names what caused the stutter.
