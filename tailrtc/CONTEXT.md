# tailrtc — context

One job: pure-C11 WebRTC, ICE, DTLS, SRTP, SCTP, and SDP media/data transport engine.

## Public interfaces

- `include/` headers consumed by `linux/` and `windows/` hosts.
- CMake library target `tailrtc` (`TAILRTC_CRYPTO_BACKEND=openssl`).

## Data and state

- Per-peer session structs, DTLS/SRTP contexts, SCTP channels, congestion controller, slab allocator.

## Invariants and gotchas

- Pure C11, zero dependency on `libwebrtc` or GUI toolkits.
- Must remain portable across Linux (GCC/Clang) and Windows (MSVC).

## Applies

- `icm/_rules/07-file-size-and-boundaries.md` — upstream files >500 lines carry `cap-exception:`
- `icm/_rules/11-stack-adapters.md` — build options and crypto backend

## Deep docs

- `tailrtc/README.md` — benchmark and architecture notes
