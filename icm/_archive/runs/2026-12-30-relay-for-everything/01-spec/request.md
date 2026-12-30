# Request (2026-12-29, verbatim; pasted by the owner)

Change the plan before I approve it: add a full relay solution, and build it BEFORE the 3.5.0 features (connection page, greyed-out actions, transfers, folders, phone screen).

Goal: everything inside Lightsout works between any two of my devices or friends over the internet, on phones and computers, without Tailscale or a similar tool. "Only chat works" should happen only when no relay can be reached.

What it must do:
1. Phones become full clients of the master server, as computers are: same masters.json list, same device-key login, same directory, mailbox and relay access.
2. The general device link (the R6 KCP stream that carries `reach`) can run through TURN. Files, folders, chat, remote control, calls and live screens then all work through the relay, still end-to-end encrypted between the devices.
3. Direct connection first, relay second, automatically. Move back to a direct connection when one becomes possible, without breaking what is running.
4. A fallback over TLS on port 443 for networks that block UDP. Work out how it shares port 443 with the web server and its certificate.
5. Devices find each other through the master server, with Nostr and the DHT as backup.
6. Phones also use TURN for calls and live screens.

Security, to fix before any public deployment:
- `is_peer_ip_allowed` in relay/src/turn_handlers.rs blocks loopback and link-local but not private ranges (10.x, 172.16-31.x, 192.168.x, 100.64.x, IPv6 private ranges). Block them, and keep an explicit option for isolated tests.
- With OPEN_NODES=1 any device that proves a key gets relay access. Add an access mode: only my devices and friends, by invitation, or public. Recommend a safe default.
- Add limits per device for speed, monthly traffic and simultaneous connections. First check whether any exist; none were found in turn.rs and turn_handlers.rs.
- State exactly what the server can still see (IP addresses, device IDs, who connects to whom, when, how much), and keep it out of the logs.

Also:
- Verify these points in the code first; they come from a side chat.
- Decide whether this is its own version before the 3.5.0 features or part of the same run, following the project's one-version-per-run rule, and renumber the plan accordingly.
- Update the parts of the current plan that this changes: the "out of scope" entry on phones and TURN, the connection page text "Phones use no master server and no TURN relay", and the greyed-out reasons.
- Keep older app versions working.
- Include end-to-end tests: both devices behind strict routers, UDP blocked, relay lost in the middle of a transfer, switching from relay to direct, and access refused to a stranger.
- Correct the deployment guide: new ports, access mode, limits, and a warning not to deploy publicly before the security fixes.

Only write the spec and the plan, then stop for my approval. No app code yet.
