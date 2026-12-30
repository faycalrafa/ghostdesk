<div align="center">

<img src="web/icon.svg" width="84" height="84" alt="Lightsout" />

# Lightsout

**Ultra-lightweight native P2P remote desktop host for Linux & Windows.**

*Linear / Obsidian Dark aesthetic · Screen-off virtual sessions · 360p to 1080p or native at a steady 30/60fps · Win+L remote unlock · Headless CLI mode · Ubuntu / KDE neon `.deb` packages*

**A [Faycal Rafa](https://github.com/faycalrafa/ghostdesk) project** · [Releases](https://github.com/faycalrafa/ghostdesk/releases) · [License (AGPL-3.0)](LICENSE) · Based on [TailRemote](https://github.com/LewisOrton/tailremote)

</div>

---

## Highlights

- **Minimalist Linear / Obsidian Dark UI everywhere** — Web viewer, Electron desktop app (`ghostdesk-desktop`), and Windows control panel built around `#111113` matte charcoal surfaces, hairline borders, `#F4F4F5` primary actions, `#8FB2F2` monospace chips, and `#4ADE80` / `#F87171` semantic telemetry.
- **Fast startup & steady 30/60fps game streaming** — resolution menu (360p, 480p, 720p, 1080p or native) and refresh menu (30, 60 or the highest rate), pre-warmed GPU backend cache, warm standby `xdg-desktop-portal` restore, DMA-BUF zero-copy capture with cursor preserved into VA-API VPP + VCN/NVENC hardware encoding, and tuned low-latency `libx264` CPU fallback.
- **Screen-off control & dual session modes (Linux / KDE Plasma 6)** —
  - **Open Session (Physical):** attach to your active desktop and auto-wake DPMS if dark.
  - **Open Session (Screen-Off Virtual):** run a KWin virtual output inside your current open session while keeping the physical monitor dark (`kscreen-doctor --dpms off`).
  - **New Isolated Session:** spawn a fresh headless `kwin_wayland --virtual` desktop isolated from your local screen, torn down cleanly when you finish.
- **Calls, live screens, people and nodes** — one entry for each person, calls with camera and screen, a separate live screen session (`See live` / `Control`) where you choose whole screen or one window when viewing, QR codes to add a friend or your own phone, and a node mode in which a computer keeps sealed messages for people who are away and passes connections on. An own unlocked phone starts with still pictures and asks once per session for smooth video unless `PROJECT_MEDIA` is allowed.
- **New in 3.6.0** — hold a device to see how it is connected; actions that cannot work are dimmed and say why; downloads and `Send files` can be paused and go on after a cut or a restart, listed in `Transfers`; `My files` on Android and `Shared with me`; a phone's screen at up to 1920 pixels on the LAN. Tried with automated tests and an emulator, not yet measured on a real phone.
- **New in 3.5.0** — your own server for your devices and friends ([`relay/DEPLOY.md`](relay/DEPLOY.md)): everything runs over it when two devices cannot meet directly, also where only web pages get through (TCP 443), and moves back to a direct connection by itself. `Let this friend control this computer without asking` now also opens the computer's screen. Tried with automated tests in isolated networks, not yet on a public server. The server image is [`fayalrafa/lightsout-relay`](https://hub.docker.com/r/fayalrafa/lightsout-relay).
- **New in 3.4.0** — chat downloads above 1 MB resume where they stopped, pace themselves to leave room for messages, and retry automatically; live screens run in their own session beside calls; Bluetooth on Linux uses LE-only sockets so it no longer crashes the kernel stack (reboot once if 3.3 hit the bug) and host shutdown is bounded.
- **New in 3.2.0** — one code that finds you, profile pictures, `Paste to clipboard` on another device of yours, a control link that lets a browser see and control your phone after your yes, a desktop app that updates itself, and the browser link of computers on by default for private and Tailscale addresses. Tried with automated tests, not yet between real devices.
- **Over the Internet** — on by default since 3.2.0, on computers and phones, once a username and passkey are set; turn it off in `Settings -> Over the internet` or with `ghostdesk internet off`. Hosts find master servers, relays and message nodes closest first (with fallback to the BitTorrent DHT, STUN and public Nostr relays), and computers that pass a self-test check (`ghostdesk node check`) can keep sealed messages or relay calls. Find somebody with their code (`ghostdesk nearby add <code>`) or with `ghostdesk nearby find <username> <code>`. Whoever knows your username and device code can learn your internet address; a master sees addresses, device IDs and who leaves a job for whom, while contents stay sealed. Not yet tested with a public master or between two real devices.
- **Finding devices and firewall** — devices are found on every network, also behind a second router. Allow TCP and UDP `7445` and UDP `5353` from your local network.
- **Win+L Remote Unlock** — detects KDE/GNOME lock state via D-Bus and unlocks securely through an auth-gated, rate-limited PAM-verified endpoint (`libpam.so.0` dynamic load).
- **Nearby sharing (beta, Linux & Android)** — devices on the same Wi-Fi, wired network, hotspot or Tailscale network find each other and send files that the receiver accepts or refuses. Set the same username and passkey on your devices and they pair by themselves: files start without asking and a paired computer opens without a code (with a direct token grant fallback when `tailscale serve` is unavailable). Android and Desktop 3-dots menus include **Copy remote desktop URL** (with token attached). On Linux, right-click a file in Dolphin and choose **Send to Lightsout** (in GNOME Files and Nemo the devices are under **Scripts**). A firewall must allow TCP 7445 and UDP 5353.
- **Chat between people (beta, Linux & Android)** — one conversation for each person with text, emoji, photos, files and voice messages; your own devices share the history and any of them delivers; **Call** from inside a chat. People meet on the same network, over Tailscale, Bluetooth or direct Wi-Fi, through a node, or over the Internet; files above 1 MB need both devices on.
- **More than the screen (beta, Linux & Android)** — friends, remote control without a picture, an Android phone as Bluetooth controller (with `PrintScreen` and all 8 left/right modifier DOM codes), walkie-talkie, shared folders, speaker, microphone and webcam, and casting from Linux to a browser by command.
- **Single desktop app for Linux (beta)** — `ghostdesk-desktop` (Electron) is the single desktop UI in v2.4.0 (replacing the retired Cairo Wayland panel and `web/hub/` browser page). Shows nearby devices, online Tailscale peers, chats, folders, channels, remote and settings in one window.
- **View screen (beta, Linux & Android)** — one full-resolution picture of another device's screen. Friends are asked every time.
- **Two Linux host builds** — Full Desktop host (`ghostdesk`, with SNI system tray and no Cairo/Pango links) and ultra-light Headless CLI-only (`ghostdesk-cli`).
- **Zero-cloud P2P over Tailscale & LAN** — powered by pure-C11 `TailRTC`, `TailHTTP`, and `TailOpus`.

Lightsout keeps its earlier technical name: package, command, service and folder names are `ghostdesk`; the full package also adds the command `lightsout`.

## Quick Install (Ubuntu 24.04+ / KDE neon / Debian)

Download the latest `.deb` from [GitHub Releases](https://github.com/faycalrafa/ghostdesk/releases):

```sh
# Full host + SNI tray
sudo apt install ./ghostdesk_*_amd64.deb
systemctl --user enable --now app-ghostdesk.service

# Desktop app UI (companion window)
sudo apt install ./ghostdesk-desktop_*_amd64.deb

# Ultra-light Headless CLI-only (no GUI deps)
sudo apt install ./ghostdesk-headless_*_amd64.deb
systemctl --user enable --now ghostdesk-headless.service
```

## First steps

1. Install on both devices, on the same Wi-Fi, wired or Tailscale network.
2. Set the same username and passkey on your own devices (`ghostdesk account set <username>`): they pair by themselves. For somebody else, choose **Ask to be friends**.
3. Open a device with `⋯` in the Linux panel, or tap it in the Android app.

A firewall must allow TCP 7445 and UDP 5353; casting also needs a temporary TCP port on the local network.

## CLI Usage

```sh
ghostdesk up [--direct] [--headless] [--preset 720p60|720p30|native] [--no-serve]
ghostdesk status
ghostdesk code [--raw]               # Print session code and the code that finds you
ghostdesk nearby add <code>          # Find the person whose code this is
ghostdesk link                       # Browser link + session code (great over SSH)
ghostdesk screen on|off|status       # Physical monitor DPMS wake/blank
ghostdesk session open|virtual|new|stop-isolated|status
ghostdesk nearby [accept|refuse <request>]   # Nearby devices and requests
ghostdesk nearby scan                        # Search every network now
ghostdesk node on|off|relay on|off|check|traffic|status|log  # Messages, relay, self-test & live traffic
ghostdesk internet on|off|status             # Be reachable by username and device code
ghostdesk nearby find <username> <code>      # Look for a device over the Internet
ghostdesk account set <username>     # Same username and passkey on your devices: they pair
ghostdesk nearby unpair <name or code>
ghostdesk connect <name or code>     # Open a nearby computer
ghostdesk nearby who everyone|paired|nobody             # Who can reach this computer
ghostdesk send --to <name or code> <file>...            # Send files to a nearby device
ghostdesk cast <name or code> <file or address> | stop  # Play it on a nearby computer
ghostdesk stop
```

## Build From Source

```sh
# Ubuntu / KDE neon dependencies
sudo apt install cmake ninja-build pkg-config gcc libwayland-dev wayland-protocols \
  libpipewire-0.3-dev libsystemd-dev libei-dev libssl-dev

# Full Desktop build
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON
cmake --build linux/build-full
ctest --test-dir linux/build-full --output-on-failure

# Headless CLI-only build
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF
cmake --build linux/build-headless

# Build both .deb packages into dist/
./scripts/build-local-deb.sh
```

## Roadmap

See [`icm/docs/roadmap-todos.md`](icm/docs/roadmap-todos.md) for upcoming work, including:
- **Discover-First → P2P Mobile Companion Linking** (mDNS LAN discovery + free STUN + lightweight gRPC/HTTP signaling broker).
- **Pre-Login SDDM Greeter Capture** (cold-boot remote login before user session start).

## License & Attribution

Lightsout is free software licensed under **AGPL-3.0-only** ([`LICENSE`](LICENSE)).
**Based on [TailRemote](https://github.com/LewisOrton/tailremote) by [Lewis Orton](https://lewiso.com/about) (AGPL-3.0).** The WebRTC (`tailrtc`), HTTP (`tailhttp`) and audio (`TailOpus`) engines, the foundations of the Linux and Windows hosts and the browser viewer come from TailRemote and were changed for Lightsout. Lightsout is a separate project, not maintained or endorsed by TailRemote's author.

It also builds on [Opus](https://opus-codec.org), [Mbed TLS](https://github.com/Mbed-TLS/mbedtls), [OpenSSL](https://www.openssl.org), [Monocypher](https://github.com/LoupVaillant/Monocypher), [KCP](https://github.com/skywind3000/kcp), [libsecp256k1](https://github.com/bitcoin-core/secp256k1), [noble-secp256k1](https://github.com/paulmillr/noble-secp256k1), [hls.js](https://github.com/video-dev/hls.js), [jsQR](https://github.com/cozmo/jsQR), [ZXing](https://github.com/zxing/zxing), [WebRTC](https://webrtc.org), [Electron](https://github.com/electron/electron), [React](https://github.com/facebook/react), [Tokio](https://github.com/tokio-rs/tokio), [axum](https://github.com/tokio-rs/axum) and [rustls](https://github.com/rustls/rustls). Thank you to their authors. Every component and licence: [`THIRD_PARTY_LICENSES.md`](THIRD_PARTY_LICENSES.md).
