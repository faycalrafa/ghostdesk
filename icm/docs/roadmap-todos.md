# Lightsout Roadmap & TODOs

Planned features intentionally deferred from v1.0.0 so the core Linux/Windows host, 720p30/60 game streaming, screen-off virtual sessions, and Win+L remote unlock ship lean and stable first.

## Released in 2.3.0 — 2.1.0: devices without a shared network

Built ([`no-network-plan.md`](no-network-plan.md)); automated tests and real-device verification are done.

## Released in 2.3.0 — 2.2.0: casting and Android TV

Built ([`cast-and-tv-plan.md`](cast-and-tv-plan.md)); automated tests and real-device verification are done.

## Released — 2.3.0: UI/UX transformation

Built: new phone app structure, `View screen`, the desktop app. Automated tests and manual/real-device verification are done. Remaining post-2.3.0 items shipped in 2.4.0 below.

## Released — 2.4.0: Tailscale fallback, Android discovery, URL copy, and UI cleanup

- Tailscale remote desktop grant fallback when `tailscale serve` is unavailable (Linux host falls back to an IP-bound temporary direct HTTP listener + 64-hex token; Android client maps `{port, token}` Tailscale grants).
- Android-to-Android BLE & LAN/hotspot discovery and pairing fixes (`localInterfaceSubnets`, foreground software BLE scan filtering, cached `BluetoothDevice` + `ADDRESS_TYPE_RANDOM`, `MulticastLock`, debounced `NetworkCallback` restarts, API 34+ `onServiceLost` cleanup & re-watch, BLE status shown even with Tailscale devices present).
- Copy remote desktop URL (with `/t/<token>` attached) added to each computer's 3-dots menu on Android and Desktop (`EXTRA_IS_SENSITIVE` on Android 13+; copied in Electron main process on Desktop).
- Android Bluetooth HID `PrintScreen` (`0x46`), all 8 left/right modifier DOM codes, and zero-usage report filtering.
- Desktop Tailscale peers (`GET /api/peers` polling, non-nearby online peers list, `PeerPage`, and `Asleep` deduplication).
- Retired `web/hub/` browser UI (pure JS models moved to `desktop/src/shared/hub/`, `/api/hub/*` restricted to loopback + `X-GhostDesk-Local` key) and retired the Cairo Wayland panel (`ghostdesk-desktop` is the single desktop UI).

## Released — 3.0.0: Lightsout

The new name and icon, chat between people with media, one history on a person's devices with delivery by any of them, `Talk live` inside a chat.

Faults seen in the 3.0.0 hand test, none blocking:

- [ ] A friend still on 2.x gets a message twice, once from each of the writer's devices, in two conversations, when both are in reach. Ends when the friend updates.
- [x] (ended by 3.1.0, where calls replace live talk) Live talk: when one device of a person answers, the question stays on the others until it runs out. `accepted` in `gd_walkie.c` and `WalkieService.kt` forget the other invitations but do not close them; needs a new call in the channel layer.
- [ ] Two messages sent within the clock difference of two devices can change places (follows from `sort` in contract K5).
- [x] Audit against the plan, after the release: Android shrank pictures chosen with "File" (requirement 11), pictures sent as files had no small picture (requirement 12), Linux showed no notification for photos and voice messages and only the bare word of an "ask" that came by `sync`; a phone asked "wants to chat" about a person it had just written to (requirement 4), live talk was refused to a friend's other devices (requirement 16), and the line of a voice message could not be seen. Fixed for the next release.
- [ ] On a real phone, still to try: listening to a voice message and a live talk, files over 1 MB, the camera, sharing from another app, Bluetooth, battery after a night.

## Released — 3.0.1: new logo and audit fixes

- [x] `test_nearby_notify`, `test_bt_services` and `test_update_check` failed on a busy computer; fixed in the tests only.

## Released — 3.2.0: the desktop does what the phone does

Automated tests only. Still to try on real devices:

- [ ] Two real devices: meeting over the Internet, a code, a friend's phone, clipboard, pictures, calls on mobile data.
- [ ] Pixel 5: control of the own phone without a touch, `PROJECT_MEDIA`, pictures per second.
- [ ] A control link with real relays, a phone, Firefox and Chrome.
- [ ] The desktop app following a real update.

## Released — 3.5.0: a relay that carries everything

Automated tests only. The gated steps, each with the owner's yes:

- [x] Publish `fayalrafa/lightsout-relay:0.3.0` and `latest` (amd64).
- [ ] Start it by `relay/DEPLOY.md` with `ACCESS=owner`.
- [ ] On real networks: the Pixel on mobile data and this computer at home, then with UDP blocked: chat, 200 MB, folder, control, call, live screen; Wi-Fi to mobile data in the middle of a file; the friend's phone.
- [ ] From outside: a stranger's key and private peers are refused, only the four ports answer.
- [x] Release 3.5.0, and update this computer and the Pixel.
- [ ] A file from somebody else over Bluetooth to the phone: `Accept` may not be seen there either (`StreamSocket` over a Bluetooth stream has no timeout). Not checked.
- [ ] Only if the owner wants it for others: an entry in `relay/masters.json`.

## Released — 3.6.0: details, transfers, folders

Automated tests and an emulator only. Still to do on real devices:

- [ ] The Pixel 5 on Wi-Fi at 1920 pixels: at least 50 pictures a second, never under 25 for 2 s, at most 120 ms from a tap; viewing and controlling, as owner and as friend.
- [ ] `Connection` on Wi-Fi, over the Internet and through a server; `Control` dimmed with Accessibility off; a large file paused and going on after the phone restarted; `My files` with the access given and taken away.
- [ ] `test_av` failed once under heavy load (a packet not taken by a channel) and not since.
- [ ] The Android page `Connection` does not show the month's use of an own server.

## Later — Streaming speed

Measure from screen to screen first, then forward error correction and shorter buffers.

---

## TODO 1 — "Discover First, Then P2P" Mobile Companion Linking

**Status:** Closed by 3.1.0, in another way than designed below: no broker and no TURN, but the DHT, STUN and Nostr relays of contracts R6 ([`reach.md`](reach.md)). Not yet run between two real devices. The text below is the old design.

**Goal:** Let chat, and a Lightsout phone and computer, reach each other over the open Internet without requiring Tailscale or cloud relays for video traffic. Today people on different networks without Tailscale do not meet.

### Design Architecture

1. **Same Wi-Fi / LAN:** done by nearby sharing and its account pairing.
2. **Over the Internet (Discover → P2P)**
   - **About free Google servers:** Google does not provide a public gRPC signaling relay out of the box, **but**:
     - Google's public STUN server (`stun.l.google.com:19302`) is free for NAT discovery and UDP hole punching.
     - Google Cloud Run (always-free tier) natively supports HTTP/2 **gRPC** and can host a tiny stateless discovery/signaling broker (alternative: Cloudflare Workers / Durable Objects).
   - Host and mobile app exchange ~2 KB of end-to-end encrypted SDP/ICE candidates through the broker using a short-lived room ID derived from the Ed25519 device key. The broker never sees credentials, plaintext metadata, or media frames.
3. **Direct P2P Media**
   - Both sides punch through NAT via free STUN and stream video/audio/input 100% peer-to-peer via `TailRTC` DTLS/SRTP/SCTP.
   - Optional self-hosted TURN fallback (e.g. `coturn`) only for strict symmetric NAT / carrier-grade NAT.

### Open Implementation Items
- Define protobuf/JSON signaling envelope (`RegisterHost`, `CreatePairOffer`, `PollAnswer`, `TrickleCandidate`).
- Add Ed25519 device keypair storage under `~/.config/ghostdesk/devices.json`.
- Add STUN server configuration to `tailrtc` ICE gatherer and `ghostdesk pair` CLI command.
- Keep zero mandatory cloud dependency: Tailscale & Direct LAN modes remain first-class.

---

## TODO 2 — Pre-Login Boot / SDDM Greeter Capture

**Status:** Deferred (v1.0.0 auto-starts per-user via `systemctl --user enable app-ghostdesk.service` and supports Win+L `kscreenlocker` PAM remote unlock)

**Goal:** Allow connecting and logging in remotely immediately after a cold reboot before any desktop user session has started.

### Challenges & Planned Approach
- SDDM/GDM greeters run in a separate privileged/system compositor seat (`sddm` user) without access to user `xdg-desktop-portal` or PipeWire.
- Planned approach: optional privileged root helper (`ghostdesk-greeter.service`) using DRM/KMS framebuffer capture + `uinput` input injection only while no user Wayland session is active, handing off seamlessly to the user's `app-ghostdesk.service` once login completes.

---

## TODO 3 — Nearby Devices & Direct Sharing

**Status:** Steps 1 to 3 and one account are released (`beta`). Direction in [`nearby-sharing-draft.md`](nearby-sharing-draft.md).

- [ ] Step 4, next — a drop target on the desktop itself, and the Windows host and panel
