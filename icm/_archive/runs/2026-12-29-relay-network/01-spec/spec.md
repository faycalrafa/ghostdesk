# Specification — Relay network: masters, caching, self-test, traffic

- Status: approved 2026-12-29 (auto-proceed)

## Goal

Lightsout finds relays and caching nodes by itself through a chain of master micro-servers, sorts them by measured distance, and uses them for calls and for sealed messages to people who are away. Any computer that passes a real test may take on this work, sees live what it carries, and is taken off the list when it stops being reliable. Release 3.3.0, `lightsout-relay` 0.2.0.

## What exists already

- `relay/` 0.1.0: node registry over WebSocket, `discover`, STUN/TURN. No client in Lightsout uses it. Any connection can overwrite another node's entry, and nothing checks that a registered node works.
- `linux/src/services/gd_node*.c`: a computer already keeps sealed messages for devices in reach (contract R7), 7 days, no byte limit for own devices, and copies each job to **every** node it meets.
- `linux/src/net/`: reach over the Internet by DHT, STUN and Nostr relays (R6). It stays; the master network is added beside it.

## Requirements

**Masters and directory**

1. `relay/masters.json` is the one canonical list. A generated C header and the relay's own copy come from it, and a test fails when they differ.
2. The host tries masters in a fixed order: compiled list, then the cached or GitHub list. The first that answers `GET /healthz` and completes the WebSocket handshake is the source of truth. The order is the same on every device, so that devices end up on the same master.
3. The GitHub list is fetched with a 4 s limit when no compiled master answers, and otherwise 60 s after the start and once a day. It is validated entry by entry, merged without duplicates, and cached in `~/.config/ghostdesk/relay-masters.json`. A start without a network is not delayed.
4. The directory (masters, relays, caching nodes) is asked for on connect, every 60 s and after a network change. When the master drops, the next one is used without a restart; an earlier one in the order is taken back when it is online again.
5. The master returns at most 8 relays and 8 caching nodes, ranked by distance hint, load and reliability. The host sorts them by the median of 3 measured round trips, 1500 ms limit, ties by lower load; nodes without an answer go last and are not used.
6. The sorted list and the source of truth are in `GET /api/hub/state`, `ghostdesk internet status` and `Settings › Over the internet`.
7. A call offers the two closest relays with short-lived credentials beside the STUN servers of today.

**Caching**

8. A sealed job is kept for at most 48 hours, by at most 3 nodes in all, and at most 5 MiB of one writer on one node. This holds on servers and on computers.
9. A message that waits goes to nodes in reach first (as today); after 30 s without one, or with none in reach, to the 3 closest caching nodes through the master. The present way over Nostr stays and is not blocked by it.
10. The receiver gets the job when it connects to a master, once; its signed `done` removes every copy and marks the message as delivered for the writer.
11. `lightsout-relay` caches only when `CACHE_DIR` is set.

**Self-test and chores**

12. `Check this computer` measures disk, memory, metered connection, connection to a master, upload speed and whether the ports are reachable from outside. The result is one of: relay and messages, messages only, neither.
13. The host itself refuses to turn on a chore that the last test does not allow. A chore that is on is turned off with a stated reason when a later test fails. The test repeats after 7 days, after the public address changed and after the master took the computer off the list.
14. The relay chore runs the packaged `lightsout-relay` as a child process in a new mode `edge`, which ends with the host.

**Traffic**

15. While a chore is on, `Settings › Node` and `ghostdesk node traffic` show each connection and job being carried: person or device code, content type, connection type with address, bytes both ways, status. The view is refreshed every 2 s only while it is open. It is held in memory and never written to a log or file.

**Reliability**

16. The master challenges each registered node when it registers and about every 60 s: a STUN answer from the stated address together with a word from the node itself, a real TURN allocation with traffic, and a stored block that must still be there at the next challenge. A node is listed only after its first pass.
17. Three failures in a row, or less than 60 % of the last ten, take the capability off the directory at once and lock the node out for 10 minutes, doubling to 24 hours.

**Credits**

18. The `.deb` packages and the About page name TailRemote and Lewis Orton (the documents already do).

## Edge cases

- No master configured or none online: nothing new is shown as broken. Everything of 3.2 works; the state says `none`; a computer can still keep messages for devices in reach.
- Offline start, captive network, GitHub down, damaged cache file, a list with bad entries: bad entries are skipped, a damaged file is ignored.
- The switch `Reach me over the internet` is off, or there is no account: no packet, name lookup or fetch.
- A master that lies: it can withhold or drop jobs and give a wrong list. It cannot read a job, forge `done`, or act as a device.
- Two nodes with one id; a node behind address translation without forwarded ports; a public address that changes; a node that vanishes during a transfer; a job sent twice; a job already done.
- A phone as the receiver: it is not connected to a master in this run, so the way over Nostr must still be used for it.
- An older host or phone (3.2) as a node or giver: the 48 hours and 5 MiB are applied by the 3.3 side.
- A computer that was a node before the update: it stays on as a caching node, is tested at the first start, and is turned off only if the test fails.
- `lightsout-relay` 0.1.0 as a master: it lacks the new handshake and is passed over.

## Decisions taken in planning (say so before approval if one is wrong)

1. **5 MiB and 48 hours hold for everybody**, also friends (50 MiB today) and own devices (no limit today, 7 days today). One rule, as the request words it. "User" is the writer: the person where a card is known, else the device.
2. **Nodes stop copying jobs to each other**, since that breaks the limit of 3.
3. **One TURN implementation.** Computers run the Rust relay as a child process instead of a second TURN server in C. Each Linux package grows by about 4 MB. Without the program the relay chore is not offered.
4. **Caching goes through the master's WebSocket**, not straight to the node: so computers behind a router can take part. The master passes sealed bytes on and sees which device writes to which.
5. **Relay owners see addresses.** The dashboard asked for needs it. A call that is relayed shows its two addresses and the device code of whoever asked for the relay. Caching nodes see device codes, not addresses. The setting's text says this, and `icm/_rules/05-security-and-secrets.md` §8 gets the exception "shown live to the owner, never stored".
6. **"No server of ours" ends** when the first master is in the list. The site and the setting's text change with this release.

## Open for the owner

- **Where the first master runs.** No public master exists, and the brief only has `example.com` addresses. `relay/masters.json` therefore starts with an empty list, and all tests use a local master. A host name with TLS (for example behind Caddy) must be entered before the release is of use. This is part of the final gated step and does not hold up the slices.

## Affected layers

`relay/` (Rust), `shared/reach/`, `linux/` (`net`, `services`, CLI, packaging), `desktop/`, `.blocks/`, CI, `site/`, `icm/docs/`.

## Out of scope

- Android as a client of a master, and Windows. Phones keep working as they do; nothing in their protocol changes.
- Relaying the general device link (KCP, R6) through TURN: only calls use TURN in this run.
- Masters that share jobs or registrations with each other; payment, rewards or public statistics.
- Setting up the owner's server, and a CI workflow for the Docker image (put off by the owner before).

## Acceptance

- `docker build --target test -f relay/Dockerfile relay` passes.
- `ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'` and `cd desktop && bun test` pass.
- `python3 .blocks/relay-e2e.py --bin linux/build-hooks/ghostdesk-cli --relay dist/relay/lightsout-relay` passes its stories `directory`, `failover`, `cache`, `limits`, `check`, `relay`, `evict` and `off`.
- `python3 .blocks/net-e2e.py --bin linux/build-hooks/ghostdesk-cli` passes unchanged.
- Pictures of `Settings › Over the internet` and `Settings › Node` in both themes, narrow and wide, beside their sibling.
