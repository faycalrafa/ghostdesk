# shared — context

One job: shared pure-C11 codecs and utilities reused by Linux and Windows hosts.

## Public interfaces

- `TailOpus.h` / `TailOpus.c` — in-tree Opus audio encoder/decoder.
- `MiniQr.h` / `MiniQr.c` — compact QR code matrix generator (used by Windows only; Linux no longer builds it).
- `transfer_pacer.h` — file transfer pacing helper.
- `reach/lo_reach.h` (`lo_seal.c`, `lo_find.c`, `lo_trace.c`) — find keys, sealing and the outer-network trace of [`reach.md`](../icm/docs/reach.md), used by Linux and Android (JNI).
- `reach/` for the Internet: `lo_net_t` (one UDP socket of the caller, `lo_net_input` / `lo_net_tick`, results by callbacks) with STUN (`lo_stun.c`), DHT (`lo_dht.c`, `lo_dht_nodes.c`, `lo_bencode.c`), meeting (`lo_meet.c`, direct first with 3 s relay wait), KCP streams (`lo_stream.c`), multi-way path probing/failover (`lo_ways.c`, `LO2` ask/back/use/at, R24), TURN client over UDP and WebSocket tunnel (`lo_turn.c`, `lo_md5.c`, R24/R25); records and knocks (`lo_record.c`, including `w`, `l`, `ways`, plus JSON and base64), Nostr events without sockets (`lo_nostr.c`), and distance probes and ranking (`lo_rank.c`, R16). Checks: `test_reach_{rank,dht,stream,nostr,turn,ways}`; fakes `.blocks/net-fakes.py`; real network by hand `.blocks/{relay-check,dht-check}.py`.
- `third_party/` — unchanged Monocypher, KCP and libsecp256k1 (`third_party/README.md`); `CMakeLists.txt` builds them with `reach/` into `lo_reach`.

## Data and state

- Stateless helpers and caller-owned buffers, except `lo_net_t` (owned by the caller, one thread only); zero dynamic external library dependencies (the third-party sources are compiled in).

## Invariants and gotchas

- Keep strictly C11-standard and warning-free under `-Wall -Wextra -Werror`.

## Applies

- `icm/_rules/07-file-size-and-boundaries.md` — file cap and boundaries
- `icm/_rules/11-stack-adapters.md` — compiler standards
