# Findings (working notes, written as the study goes on)

Marks: **measured** (tried on the owner's devices on 2026-12-27), **code** (read in the source), **web** (source linked), **open** (not known yet).

## F1 — Nearby detection today

- measured: this computer 192.168.0.174, Pixel 5 192.168.0.122 (Lightsout 3.0.1), OnePlus 8T 192.168.0.112, all behind the Tenda. In 45 s both phones answered 7 of 7 mDNS questions. `ghostdesk nearby` lists both. TCP 7445 of both phones is reachable from the computer, and the computer's from the Pixel over Wi-Fi and Tailscale.
- measured: `ufw` is installed but switched off (`ENABLED=no`). The firewall is not the cause.
- So detection works on one plain Wi-Fi network. It fails in these cases:
  1. code: Linux asks and announces on **one interface only**: `tr_nearby_local_address()` follows the multicast route (the default route), and `tr_nearby_discovery_main()` opens one announcer and one browser with it. A computer that is online by cable and shares its own hotspot never asks on the hotspot. This fits "a friend on the network I share for him was not found". Not reproduced yet.
  2. code: both sides **refuse addresses outside their own subnets**: `tr_nearby_peer_allowed()` and `isNearbyAddress()`. A device on 192.168.1.x is dropped from 192.168.0.x even when it can be reached, also when it comes as a mesh hint.
  3. code: there is **no search without multicast**. When a router or phone drops multicast, nothing else is tried until some other device passes on an address.
  4. code: Android uses the system's `NsdManager` only; how it treats an own hotspot differs between versions and makers.
  5. code: the Android round hides a device after one failed 1 s connection.

## F2 — Two routers behind each other (192.168.1.1 → 192.168.0.1)

- measured: from 192.168.0.174, 192.168.1.1 answers at hop 2. The inner side can reach the outer side.
- The outer side cannot reach the inner side: the Tenda translates addresses (NAT). Multicast does not cross it (mDNS and LocalSend stay on the link).
- So only the inner device can open the connection, and the outer one needs a way to ask it to do so.
- Without any code: the Tenda in access point mode puts everything into one network.

## F3 — How LocalSend finds devices (`/home/faycal/perso/localsend`, Apache-2.0, commit 0ec50e58)

Source: `packages/core/src/multicast/{mod,socket}.rs`, `discovery/{mod,store}.rs`, `util/interface.rs`.

1. **One socket for each interface address**, joined and pinned to that interface (`bind_multicast_sockets`). An unusable interface is skipped. This is what finds devices on an own hotspot.
2. Own group 224.0.0.167 port 53317, inside 224.0.0.0/24 because some Android devices receive only that range; an IPv6 link-local group beside it.
3. An announcement is sent three times (100, 500, 2000 ms). The answer is not multicast but a direct TLS request to the announcer, so one lost direction is enough to work.
4. In steps: multicast and known addresses at once; when nothing answered within 1 s, every address of the own /24 is asked directly (50 at a time, 500 ms each).
5. Several addresses are kept for one device; a device that reached us is called back to test the way out.
- It does **not** cross two routers: TTL 1, and the search covers only the own /24. For F2 we need more than LocalSend has.
- To copy: the technique, written anew in C and Kotlin (no code copied, so no licence question).

## F4 — Finding people over the Internet without an own server

- web: **Magic Wormhole needs a server** ("Mailbox Server") for two devices to find each other, by default the project's own; a second one passes data on when no direct way exists. It is not serverless. <https://magic-wormhole.readthedocs.io/en/latest/welcome.html>, <https://magic-wormhole.readthedocs.io/en/latest/server-protocol.html>
- web: a project called "ZWormHole" was not found; taken as Magic Wormhole until the owner says otherwise.

| Way | Server of ours | Who runs the shared part | Fits C11 and Kotlin | Remark |
|---|---|---|---|---|
| BitTorrent Mainline DHT, signed records (BEP 44) | no | millions of BitTorrent clients | yes, small UDP protocol | record up to 1000 bytes, gone after about 2 h, renew hourly |
| Pkarr | no | the same DHT | Rust | the same idea; proves it is used in practice |
| iroh | no, but the maker's | n0 by default; DHT is opt-in | Rust | public relays are rate limited, "for development and testing" |
| HyperDHT | no | Holepunch start nodes | Node.js | small network, one maker |
| Tor onion services | no | Tor volunteers | needs the whole Tor program | works behind every NAT, slow, no calls or screens |
| Magic Wormhole | yes | one mailbox server | Python, Rust | see above |

- measured from this computer, behind both routers: the DHT answers; the outside UDP port is the same for three STUN servers, the kind of NAT that lets direct connections through. BEP 5 `announce_peer` with `implied_port` did not give back our outside port, so it is not reliable here.
- web: BEP 44: at most 1000 bytes, may expire after 2 h, renewed about hourly, ed25519 signature, rising `seq`. <https://www.bittorrent.org/beps/bep_0044.html>
- web: `jech/dht` (MIT, C) has only peer search and announcing, no BEP 44. <https://github.com/jech/dht>
- web: a large measurement found about 70 % success for making a direct way through two NATs, given that the steps before worked. <https://arxiv.org/abs/2510.27500>. Mobile networks tend to be worse. The rest needs a device that passes the encrypted data on.

## F5 — Android: what remote control can do

- code: control exists already (`RemoteAccessibilityService`, service `remote`), and one picture at a time (service `screen`). Live video of a phone does not exist.
- web: live video needs `MediaProjection`: Android asks the phone's owner **every time**, and a permission can be used once; it ends when the screen locks (Android 15 QPR1 and newer). <https://developer.android.com/media/grow/media-projection>
- So "full control" is possible when the owner has switched on the accessibility service and says yes; a phone that nobody holds cannot be watched live.
- web: from Android 13 on, an app installed from a file must first be allowed under "Allow restricted settings". <https://support.google.com/android/answer/12623953>
- web: Android 17 needs `ACCESS_LOCAL_NETWORK` for local connections once an app targets 37; the app targets 36, so not yet. <https://developer.android.com/privacy-and-security/local-network-permission>

## F6 — QR and the computer as a node

- code: the QR scanner was removed on 2026-12-25 (`75a7e69`, Linux `a7984eb`) in favour of links. The encoder `shared/MiniQr.c` is still there; CameraX is still a dependency; a decoder is not.
- The computer as a node: no specification, plan or roadmap entry holds that request (searched `icm/`). What exists: any **own** device that has a message delivers it (`gd_sync*.c`, `SyncService.kt`), and devices pass on addresses (`tr_nearby_mesh.c`). Nothing is held for other people, there is no setting and no log for it.

## F7 — Test of the DHT with a signed record (measured, 2026-12-27)

A random 900-byte record under a throw-away ed25519 key, from this computer behind both routers: way to the 8 nearest nodes 7.2 s, stored on 14 nodes (1 refused), read back through a second socket after 2.8 s, 7 copies. No personal data was sent. So a record of a device's present addresses, renewed hourly, can be found without a server of ours. Not tested: from mobile data, and a direct connection between two different NATs.

## F8 — Lighter than Tor, for pairs without a direct way and without a relay

Tor's weight here is not only the program: every byte takes six relays (three for each side), which hides who talks to whom. We need reachability, not anonymity. None of these was tried by us yet.

| Way | Carries | What it needs | Remark |
|---|---|---|---|
| Nostr public relays | messages, call setup, "I am looking for you" | a WebSocket client and secp256k1 signatures; no extra program | independent volunteers, several used at once; used by others for WebRTC setup; not for sound or pictures; a relay sees the address and the times, not the content |
| Yggdrasil | everything, also calls | a Go library in the host and the app, public volunteer peers | encrypted end to end; "early-stage", no outside audit; memory not published |
| Veilid | messages, small data | a Rust library | like Tor without exits, young, changes much |
| libp2p public relays | start of a connection | a large library | usual limits 2 min and 128 KB |
| Tor (arti) | messages; too slow for calls | whole Tor client | a study measured 4 percentage points more battery in 12 h on 4G |

Proposal: DHT to find → direct → a Lightsout computer in node mode as relay → Nostr relays for messages and call setup only. Live calls then need a direct way or a node.

Sources: <https://github.com/nostr-protocol/nips>, <https://unpkg.com/trystero@0.25.2/README.md>, <https://yggdrasil-network.github.io/about.html>, <https://veilid.com/docs/overview/>, <https://pkg.go.dev/github.com/libp2p/go-libp2p/p2p/protocol/circuitv2/relay>, <https://usenix.org/conference/usenixsecurity23/presentation/hugenroth>, <https://community.torproject.org/onion-services/overview/>

## F9 — The OnePlus behind the other router (measured, 2026-12-27)

OnePlus 8T on the outer router at 192.168.1.19, this computer on the inner one at 192.168.0.174: ping answers, TCP 7445 opens, and a real Lightsout `hello` over TLS got `{"name":"OnePlus 8T","device":"phone","user":"<username>"}` with the right key (code withheld). `ghostdesk nearby` does not list it. So the network lets us through and only the address rule (F1.2) hides it. The other direction was not tried; the inner router should block it.

`nearby-friends.json` here holds two entries for one person: "nouh's Z Fold5" (user `nouhcc`) and "NouhLinux-pc" (user empty at the time). Friends are stored by device, which is why he is shown twice.

## F10 — Decision

Nostr relays are the last step, for messages and call setup only (owner, 2026-12-27). Live calls need a direct way or a computer in node mode.

## F11 — Nostr relays (measured, 2026-12-27, only their public information page was read)

Answered in under 0.8 s, no fee, sign-in or restriction listed, messages of 128 KB and more: relay.damus.io, nos.lol, relay.primal.net, relay.snort.social, nostr.mom, offchain.pub, relay.nostr.net, nostr.oxtr.dev. Not usable: relay.nostr.band (no answer), nostr-pub.wellorder.net (503). relay.snort.social does not list NIP-40 (expiry). **Not tested: whether they accept our own event kinds**; Slice 23 tests that first and says what to do when they do not.

## F12 — Building blocks

NDK 28.2.13676358 is on this computer; the app has no native code yet. Published versions seen on 2026-12-27: `io.github.webrtc-sdk:android` 150.7871.10, `com.google.zxing:core` 3.6.0, libsecp256k1 v0.8.0, Monocypher 4.0.3, KCP 2.1.1. Electron has WebRTC, echo cancellation and screen capture built in; its page is locked down today (all permissions refused, `connect-src 'none'`).

## F13 — Nostr relays with our own event kinds (measured, 2026-12-27, Slice 23)

`.blocks/relay-check.py`, throw-away keys, random content: a kind 20445 to a live subscriber, and a stored kind 4455 with an expiration read back over a new connection.

| Relay | 20445 | 4455 of 48 KiB | 4455 of 45 KiB |
|---|---|---|---|
| relay.damus.io | HTTP 503 at both tries | not reached | not tried |
| nos.lol | yes | refused, `event too large: 65981` | yes |
| nostr.mom | yes | refused, `event too large: 65981` | yes |
| relay.primal.net | yes | yes | yes |
| offchain.pub | yes | yes | yes |
| relay.snort.social | yes | yes | not tried |
| relay.nostr.net | yes | yes | not tried |
| nostr.oxtr.dev | refused, `blocked` | refused | not tried |

With 48 KiB only two of the five relays of R6 took both kinds. Decision (made as the owner asked): the list of R6 stays and the limit of a mail event is **45 KiB** of sealed job; four of the five then take both (relay.damus.io was out of service). `relay.snort.social` and `relay.nostr.net` would do as replacements (the first does not list NIP-40, F11).

## F14 — DHT through the C code (measured, 2026-12-27, Slice 23)

`.blocks/dht-check.py`, one random 900-byte record under a throw-away key: three runs stored it on 9, 8 and 6 nodes and read it back through a second socket with 7, 1 and 3 copies; put took 6.0 to 12.3 s, get 5.8 to 12.0 s (a lookup ends at the latest after 12 s). The two STUN servers saw the same outside port.

