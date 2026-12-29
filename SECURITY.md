# Security Policy

## Security Model

Lightsout is designed around peer-to-peer, end-to-end encrypted remote access:

- **Tailscale mode (default)**: All signaling and media run directly over your private Tailscale WireGuard tailnet via Tailscale Serve HTTPS (`7443`) and WebRTC DTLS/SRTP, with no third-party relay servers and no Lightsout account.
- **Direct Mode (LAN / VPN)**: Serves the web UI, authentication, and signaling over plain HTTP (no built-in TLS) using a host-generated access token, per-IP rate limiting, and `HttpOnly`/`SameSite` session cookies, with WebRTC DTLS/SRTP for media and data. Because HTTP authentication and WebRTC signaling are unencrypted, an active or passive attacker on an untrusted LAN can intercept the access token or session cookie, or perform a man-in-the-middle attack on signaling SDP (including DTLS fingerprints). Use Direct Mode only on a trusted private LAN or inside an encrypted VPN/mesh tunnel, and never expose the Direct Mode port to the public internet or untrusted networks.
- **Privileged input (Remote Unlock)**: On macOS, uses a minimal local-only `SMAppService` LaunchDaemon that accepts input only from the authenticated local host process for the active console user. On Windows, runs via a `LocalSystem` Windows Service that launches the host in the active console session for Session 0, lock-screen capture, and SAS (`Ctrl+Alt+Del`) access, and requires a protected admin-only installation directory (such as the standard installer).

## Defaults of 3.2.0

- **Reach me over the internet is on** on computers and phones. It sends nothing before a username and passkey are set. With them, sealed addresses go to the BitTorrent DHT, and STUN servers and Nostr relays see the public address. Anyone who knows your username and device code can learn your addresses. Turn it off in `Settings -> Over the internet` or with `ghostdesk internet off`. A computer keeps a stored "off"; a phone is turned on once and says so with `Turn off`.
- **The browser link of a computer (`Let browsers in with a link`) is on**, also with Tailscale. Until you choose it yourself, only private and Tailscale addresses are let in.
- **Your own phone can be controlled by your own devices without a question** (`My devices need no yes`), only while it is unlocked and its accessibility service is on, with a notification with `Stop`. Whoever knows your username and passkey is an own device. Friends and strangers never get this.

## What a code and a control link give away

- **The code that finds a person** (`lightsout://me/…`) tells every reader your device id, username, device name, local, Tailscale and public addresses, and up to two nodes. It holds no secret and lets nobody in: it leads to an ordinary friend request.
- **A control link** of a phone holds 32 random bytes after `#`, which never reach a web server. Whoever has it can ask, also while `Reach me over the internet` is off; nothing is shown or done before your yes and Android's question, every time. It ends after 10 minutes unused or with `Stop`. Relays see two throw-away keys, sizes and times; STUN servers see the public address; phone and browser learn each other's addresses. The page is served by GitHub Pages, so whoever can change that repository could change it.

## Explicitly Out of Scope

The following are intentional design boundaries and are not treated as security vulnerabilities:

- **Tailnet peer trust**: In Tailscale mode, access control is delegated to Tailscale ACLs and node sharing. Lightsout is designed for unattended access and intentionally does not add per-session approval prompts or secondary account matching on top of Tailscale.
- **Direct Mode transport and short codes**: Direct Mode is for trusted LAN/VPN networks only (plain HTTP signaling with a 6-character code and per-source exponential backoff).
- **Authorized viewer actions**: Once a viewer is authorized to control the remote desktop, normal desktop actions (such as file uploads, clipboard sync, or triggering an official signed host update) are expected behavior, not privilege escalation.
- **Personal file transfers**: Files transferred between your own devices intentionally omit forced Mark-of-the-Web or quarantine attributes.
- **Update checks and unsigned test builds**: Periodic update checks contact `https://github.com/faycalrafa/ghostdesk/releases/latest/download/latest.json` (no analytics or user tracking). Self-built or unsigned development builds intentionally skip release signature pinning.
- **Unverified static/automated scans**: Reports must include a concrete, reproducible proof of concept against a running current release rather than unverified static-analysis or automated checklist output.

## Release Integrity & Privacy

- Official published releases on `github.com/faycalrafa/ghostdesk/releases` are built directly from public source on GitHub-hosted Actions runners and ship with SHA-256 checksums (`SHA256SUMS.txt`), GitHub build provenance attestations, and OS code signatures (Apple Developer ID signing and notarization on macOS; Authenticode EV on Windows when signing is configured; unsigned CI or fork builds are for testing only).
- Lightsout collects zero telemetry, analytics, or user data (aside from standard HTTPS requests to `https://github.com/faycalrafa/ghostdesk/releases/latest/download/latest.json` when checking for updates). All video, audio, and input stays peer-to-peer on your own network.

## Supported Versions

Security fixes are released for the latest version of Lightsout.

| Version | Supported |
| :--- | :--- |
| Latest release | Yes |
| Older releases | No (please update to the latest release) |

## Crash Dump & Diagnostic Privacy

- **Do not attach `.dmp` process/memory dumps or public cloud-drive dump links to public GitHub issues**, as memory dumps may contain private paths, clipboard contents, or session data.
- For public bug reports, share only redacted `ghostdesk status` output, `Copy for AI` diagnostics, or plain-text stack traces.
- If a raw crash dump is requested for investigation, send it privately through [GitHub Private Vulnerability Reporting](https://github.com/faycalrafa/ghostdesk/security/advisories/new) (prefer minimal thread/stack minidumps over full memory dumps). Dumps are deleted immediately after investigation.

## Reporting a Vulnerability

**Please do not report security vulnerabilities through public GitHub issues.**

Instead, use **[GitHub Private Vulnerability Reporting (Security Advisories)](https://github.com/faycalrafa/ghostdesk/security/advisories/new)** to send a private report directly to the Lightsout maintainers.

Please include:
- A clear description of the vulnerability and potential impact
- Steps to reproduce or a minimal proof of concept
- Affected platform (macOS, Windows, Linux / Omarchy, or Web viewer) and Lightsout version

I aim to acknowledge reports within 48 hours and coordinate a fix before public disclosure.

## Security Acknowledgments

Thanks to the following community members for responsibly reporting security improvements:

- **v2.3.0**: @ATTILA-KRB, @BenjaminJornet, @gavinmcfall, @imateusdev, @Laertees, @Liam-G, @sancri430-dev, @stilwellj1983, @sudoBrandino
