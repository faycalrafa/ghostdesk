# Specification — A relay that carries everything

- Status: approved 2026-12-29

## Goal

Everything in Lightsout works between any two of the owner's devices or friends over the Internet, on phones and computers, without Tailscale. Two devices connect directly when they can and through a relay when they cannot. Only when no relay can be reached does chat alone remain.

## Decision: a version of its own

The rules allow one run at a time and one version for each run (`icm/_rules/01-change-pipeline.md` §3, `icm/_rules/08-git-and-release.md` §2). So: **3.4.0** is released first (built, installed, not published), then **3.5.0** is this relay run with `lightsout-relay` **0.3.0**, then **3.6.0** is the features run. Its plan moved to `icm/docs/plans/3.6.0-details-transfers-folders/` and is adjusted there. One run for both would hold the relay back until every screen of the features is done.

## Facts verified (2026-12-29)

From the side chat:

- **V1 — true, and proven.** `is_peer_ip_allowed` refuses unspecified, multicast, loopback and link-local only. The published image 0.2.0, run alone on this computer, gave permission for `10.0.0.5`, `172.17.0.1`, `192.168.1.1` and `100.64.0.9`, and refused `169.254.169.254` and `127.0.0.1`. A holder of a credential can send UDP to other containers and private machines beside the server.
- **V2 — true, and wider than said.** `on_turn` needs only a proved key, and anybody can make a key. `OPEN_NODES=1` decides who may register a node and whether the server hands out its **own** relay. The directory, the mailbox and credentials for every registered relay are open to any proved key also without it.
- **V3 — true.** There is no limit for a device. What exists: 256 allocations for the whole server, a credential valid for an hour, 10 credentials a minute **for each connection**, 5 MiB of mail for each writer. One credential got 21 allocations of 21 asked for: one device can use up the whole server. No limit of speed or traffic anywhere, and none on the number of connections.

Found beside them:

- **V4** Client addresses are in the log: `allocation created for <ip:port> -> …`, `auth failed from <ip:port>`; device ids too: `node registered: <id>`.
- **V5** `CreatePermission`, `ChannelBind` and `Refresh` check that a credential is good, not that it is the one that made the allocation.
- **V6** The server's own public address is not refused as a peer, so its other public services can be reached through it.
- **V7** `join` and `signal` pass messages between connections **without any proof**, under any name. No app uses them; only `relay/tests/integration.rs` does. `GET /api/nodes/discover` lists relays to anybody; no app uses it.

How the link works today:

- **F1** Every byte of an Internet link goes through one function, `lo_net_ops_t.send(to, data)`, and comes in through `lo_net_input(from)`, in C code that Linux and Android share (`shared/reach/`). A relay below that point needs no change above it: TLS between the devices, `reach`, files, folders, chat, remote control, and the calls that already pass their datagrams through `reach` (`gd_call_bridge.c`, `CallBridge`).
- **F2** A stream is tied to one address (`lo_stream.peer`) and dies after 30 s of silence. KCP repeats what is lost, so a change of address in between loses nothing.
- **F3** The meeting (`lo_meet.c`) takes the first address that a valid `LO1` came from. A TURN permission is for an address without its port. So a device behind a router that gives a new port to each destination can still be met at the relay, **also when its app is old**: to it the relay is only one more address in the knock.
- **F4** Knocks go through Nostr relays and the DHT only. The knock waits for the DHT lookup to end.
- **F5** A phone is no client of a master: the list, the login, the directory, the mailbox and TURN are C code of the host (`gd_dir*.c`, `gd_masters*.c`).
- **F6** Both WebSocket clients refuse binary frames.
- **F7** 3.3 and 3.4 computers go on to the next server after an `error` in the login. So a server that refuses them does no harm.

## Design

1. **Link over the relay.** The TURN client is written once, in `shared/reach/`, under `lo_net`. An address gets a small mark that says through which relay it is reached. One allocation for each device serves all its links.
2. **Direct first.** Both sides try the direct addresses at once. The relay address is in the knock, but nothing is let through it for 3 s. A link on the relay looks for a direct way when the network changes, after 10 s, 30 s, and then every 2 min, and moves when three probes in a row came back. When a direct way goes silent for 4 s while data waits, it moves to the relay.
3. **Port 443.** TURN messages travel as binary messages of a WebSocket at `wss://<server>/relay`. The web server in front (Caddy) already owns port 443, the certificate and its renewal, and passes a WebSocket on like any page. Nothing is shared at the level of the port: no second certificate, no extra module, no second address. The alternative, `turns:` on 443, would need a web server that tells TURN from web pages before decrypting, which plain Caddy does not do.
4. **Calls and live screens.** WebRTC gets the relay over UDP as a TURN server, on phones too. Where UDP is blocked, WebRTC cannot use the WebSocket; its datagrams then go through the link, as they do today over `reach`.
5. **Finding each other.** The server passes the same sealed knocks as a Nostr relay does, at once and without storing them. Nostr and the DHT are used at the same time, so nothing waits for a server that is away.
6. **Whose server.** A server is in `masters.json` (for everybody) or added in the app by a link (own server). A friend learns of an own server when both become friends or next meet, if the owner lets friends use it.

## Requirements

### Link
1. Two devices of 3.5, each behind a strict router, have chat, files, folders, remote control, a call and a live screen, without a node and without Tailscale.
2. One device of 3.5 and one of 3.1 to 3.4 have the same, as long as the old one may use UDP.
3. A direct way is used whenever it works within 3 s. A link over the relay moves to a direct way without ending a file, a control session, a call or a live screen, and back.
4. When a relay goes away the link moves to another way within 10 s, if there is one. If the link ends, a file goes on where it stopped (R20).
5. With UDP blocked everything of requirement 1 works through port 443. It is slower, and the app says so.
6. The relay sees sealed bytes only. Both devices prove their keys to each other through it, as on every other way.

### Phones
7. A phone uses the same list, order, login, directory and mailbox as a computer. In the background it keeps one connection to one server, with a ping every 4 min.
8. A phone uses TURN for calls and live screens.

### Finding
9. A knock goes to every connected server, to Nostr and to the DHT at once. With a common server a device is found within 2 s.

### Server: access
10. `ACCESS` = `owner` (default), `invite` or `public`.
    - `owner`: the owner's devices and, unless switched off, their friends.
    - `invite`: these, and whoever entered an invitation of the owner (uses and days are chosen; it can be taken back).
    - `public`: every device that proves its key, with the small limits.
11. The first device that enters the `SETUP_CODE` owns the server. The code works once. Without an owner and without a code the server refuses everybody and says why in its log.
12. A device that is not let in gets `not allowed` after its proof and is disconnected: no directory, no mailbox, no relay, no knocks. Its app goes on to the next server and shows `This server is private.`
13. `OPEN_NODES=1` means only that devices which are let in may offer themselves as relay or mailbox. It no longer opens the server.

### Server: limits
14. For each device, over all its connections together:

| | Own devices and friends | `public` | Setting |
|---|---|---|---|
| Speed, each direction | 20 Mbit/s | 4 Mbit/s | `DEVICE_MBIT` |
| Traffic in a month | 50 GB | 5 GB | `DEVICE_MONTH_GB` |
| Relay connections at once | 8 | 4 | `DEVICE_ALLOCATIONS` |
| Connections to the server at once | 3 | 2 | `DEVICE_CONNECTIONS` |

15. For the whole server: `MONTH_GB` (500), `MAX_MBIT` (200), 30 connections from one address, 10 s to prove a key. At a limit new relay connections are refused and running ones slow down (speed) or end (month). The app says which limit and until when.
16. What is counted is what a device sends and receives through the relay. The server's own traffic is about twice that.
17. Counters survive a restart. They hold a short device mark, the month and the bytes, nothing else, and go after 60 days.

### Server: safety
18. Refused as a peer, always: unspecified, loopback, link-local, private (10/8, 172.16/12, 192.168/16), carrier (100.64/10), documentation, benchmark, multicast and reserved ranges; for IPv6 also unique local `fc00::/7`, and addresses that carry an IPv4 one (`::ffff:`, `64:ff9b::/96`, `2002::/16`), judged by it; every port under 1024; the server's own address except the port of a living allocation, which is served in memory.
19. `ALLOW_PRIVATE_PEERS=1` lifts this for isolated tests. The server does not start with it when `NODE_PUBLIC_IP` is a public address.
20. Only the credential that made an allocation may change it. `join`, `signal`, `discover` and `/api/nodes/discover` are removed.
21. The same rules and limits hold for home computers that relay for others.

### What a server sees
22. This text stands in the guide, on the site and in the app:

> **Your server can see** the internet address and the device ID of every connected device; which devices send each other a knock or leave a message; which addresses use the relay, when, for how long and how many bytes. With the owner's list it also knows which devices are yours and which are friends'.
> **It cannot see** names, messages, files, screens, sound, or what a connection is used for.
> **It keeps** the list of allowed devices, this month's and last month's byte counts, and sealed messages for up to 48 hours.
> **Its log has** none of this: no addresses, no device IDs, no names.

23. The log holds only: start and stop, settings without secrets, counts each hour, and errors without an address or id.

### App
24. A page `Servers` on both apps: the servers in their order, the state (`Connected`, `Private`, `Not reachable`, `Month used up`), `Add a server`, and for an owned one: friends on or off, devices with this month's use, invitations, `Remove a device`.
25. A device's state line says `Through a relay` or `Through a relay (port 443)`.

### Compatibility
26. 3.3 and 3.4 computers work with a 0.3.0 server that lets them in. 3.5 apps work with a 0.2.0 server: without knocks, port 443 and `not allowed`.

## Edge cases

- Both sides on different servers: each allocates at its own; the relays send to each other.
- Both on the same server: served in memory, never through the router in front.
- A device that is taken off the list: its connections and allocations end within 5 s.
- A credential ends in the middle: refreshed at 50 min, without a gap.
- The phone changes from Wi-Fi to mobile data in the middle of a file: the link moves to the relay and then to a direct way.
- The mobile network gives several outside addresses: the relay lets through only the one it was told; the app then uses port 443.
- The clock of a phone is wrong: the credential comes with `ttl`, never judged by the phone's own clock.
- The month changes while a limit holds: it opens at 00:00 UTC on the first.
- `access.json` is damaged: set aside, nobody is let in, the log says so. It is never read as "everybody".
- Networks that open TLS themselves, or allow a proxy only: not supported; the app says `This network does not let Lightsout through.`

## Out of scope

- IPv6 between devices: the link is IPv4, as today.
- One server passing knocks to another. Devices connect to at most three servers instead.
- Payment, accounts by e-mail, a web page to manage the server beyond the present `/admin`.
- Hiding from the server who talks to whom.
- The features of 3.6.0.

## Acceptance

- The end-to-end stories in containers: `strict` (both behind routers with a port for each destination: chat, file, folder, control, call signals), `blocked` (UDP blocked on one side, then on both), `lost` (the relay is killed in the middle of 40 MiB; the same SHA-256, no start from zero), `direct` (starts on the relay, the router opens, the link moves, the file never stops), `stranger` (refused everywhere in the login, the TURN server and the tunnel), `old` (3.4.0 against 3.5.0), `limits`, `private` (no packet reaches a private neighbour of the relay).
- On real networks with the owner: the Pixel on mobile data and this computer at home, with UDP and with it blocked.
- Then the server may be opened to others. **Not before.**

## Points to confirm

1. Default access is `owner`, with friends allowed. A friend's use counts against your server's traffic.
2. An own server is added in the app and does not have to stand in the public `masters.json`.
3. The limits of requirement 14.
