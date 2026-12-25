# GhostDesk Roadmap & TODOs

Planned features intentionally deferred from v1.0.0 so the core Linux/Windows host, 720p30/60 game streaming, screen-off virtual sessions, and Win+L remote unlock ship lean and stable first.

## TODO 1 — "Discover First, Then P2P" Mobile Companion Linking

**Status:** Planned (not implemented in v1.0.0)

**Goal:** Pair a future GhostDesk mobile companion app with a desktop/laptop host seamlessly over both LAN and the open Internet without requiring Tailscale or cloud relays for video traffic.

### Design Architecture

1. **Same Wi-Fi / LAN (zero external servers)**
   - Reuse existing `linux/src/mdns/tr_mdns.c` mDNS advertisement (`_ghostdesk._tcp.local`).
   - Mobile app discovers host immediately → scans QR / confirms 6-digit PIN → exchanges Ed25519 public keys → direct P2P `TailRTC` UDP stream.
2. **Over the Internet (Discover → P2P)**
   - **About free Google servers:** Google does not provide a public gRPC signaling relay out of the box, **but**:
     - Google's public STUN server (`stun.l.google.com:19302`) is free for NAT discovery and UDP hole punching.
     - Google Cloud Run (always-free tier) natively supports HTTP/2 **gRPC** and can host a tiny stateless discovery/signaling broker (alternative: Cloudflare Workers / Durable Objects).
   - Host and mobile app exchange ~2 KB of end-to-end encrypted SDP/ICE candidates through the broker using a short-lived room ID derived from the QR/Ed25519 device key. The broker never sees credentials, plaintext metadata, or media frames.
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

**Status:** Deferred (v1.0.0 auto-starts per-user via `systemctl --user enable ghostdesk-host.service` and supports Win+L `kscreenlocker` PAM remote unlock)

**Goal:** Allow connecting and logging in remotely immediately after a cold reboot before any desktop user session has started.

### Challenges & Planned Approach
- SDDM/GDM greeters run in a separate privileged/system compositor seat (`sddm` user) without access to user `xdg-desktop-portal` or PipeWire.
- Planned approach: optional privileged root helper (`ghostdesk-greeter.service`) using DRM/KMS framebuffer capture + `uinput` input injection only while no user Wayland session is active, handing off seamlessly to the user's `ghostdesk-host.service` once login completes.

---

## TODO 3 — Nearby Devices & Direct Sharing

**Status:** Overall direction in [`nearby-sharing-draft.md`](nearby-sharing-draft.md); its local-network pairing replaces the LAN part of TODO 1.

- [x] Step 1 — find devices on Wi-Fi or a wired network and send files with accept or refuse, Linux and Android (v1.7.0, `beta`). Tried on 2026-12-24 between a Pixel 5 and a KDE computer on one Wi-Fi, both ways.
- [x] Step 2 — Tailscale discovery, phones included, and the file manager menu `Send to GhostDesk` (v1.8.0, `beta`). Tried on 2026-12-25 between a Pixel 5 and a KDE computer over Tailscale, both ways
- [x] Step 3 — pairing from either side by comparing a number or typing a passkey the owner chooses; files of paired devices start without asking, and pairing never gives remote control (1.9.0, `beta`). Tested on one computer only, not yet between real devices
- [x] One account — the same username and passkey pair devices by themselves, for files and remote control; one row per device (1.10.0, not yet released, `beta`). Not yet tried between real devices
- [ ] Step 4, next — a drop target on the desktop itself, and the Windows host and panel
