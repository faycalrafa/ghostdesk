# GhostDesk Roadmap & TODOs

Planned features intentionally deferred from v1.0.0 so the core Linux/Windows host, 720p30/60 game streaming, screen-off virtual sessions, and Win+L remote unlock ship lean and stable first.

## Done, unreleased — 2.1.0: devices without a shared network

Built ([`no-network-plan.md`](no-network-plan.md)); its tests pass; the real-device checks are still to do.

## Done, unreleased — 2.2.0: casting and Android TV

Built, not released ([`cast-and-tv-plan.md`](cast-and-tv-plan.md)); its tests pass; real-device checks are still to do.

## Done, unreleased — 2.3.0: UI/UX transformation

Built, not released: new phone app structure, `View screen`, the desktop app. Open: Tailscale peers that are not nearby devices in the desktop app, then retiring the Cairo panel and `web/hub/`; `PrtSc` and the Generic gamepad's Shift and Ctrl over Bluetooth.

## Later — Streaming speed

Measure from screen to screen first, then forward error correction and shorter buffers.

---

## TODO 1 — "Discover First, Then P2P" Mobile Companion Linking

**Status:** Planned (not implemented in v1.0.0)

**Goal:** Pair a future GhostDesk mobile companion app with a desktop/laptop host seamlessly over both LAN and the open Internet without requiring Tailscale or cloud relays for video traffic.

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
