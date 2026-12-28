# `relay/` — context

One job: ultra-minimal static Rust STUN/TURN relay and WebSocket signaling micro-server (`lightsout-relay`), packaged as a `FROM scratch` Docker image (`fayalrafa/lightsout-relay`).

## Public interfaces

- `MODE=all` (default): HTTP/WS control plane (`PORT`, default `8080`), blind STUN/TURN UDP relay (`STUN_PORT`, default `3478`), and fail-closed embedded dashboard (`/admin`).
- `MODE=signal`: HTTP/WS control plane only (`GET /healthz`, `GET /ws`, `GET /signal`, `GET /api/nodes/discover`); `/admin` disabled.
- `MODE=relay`: blind STUN/TURN UDP relay + outbound WS/WSS heartbeat client to `SIGNAL_URL`; no HTTP listener or `/admin`.
- Admin API (`MODE=all` with `ADMIN_TOKEN` or `ADMIN_USER`+`ADMIN_PASS`): `GET /admin`, `/admin/api/stats`, `/admin/api/nodes`, `/admin/api/logs?level=&limit=`.

## Data and state

- In-memory TTL node registry (`registry.rs`), atomic counters + `/proc/self/statm` & `stat` footprint (`metrics.rs`), bounded 400-line JSON ring buffer (`logbuf.rs`), stateless HMAC-signed TURN nonces (`stun_wire.rs`), active UDP relay allocations (`turn.rs`, `turn_handlers.rs`). Zero config files or database required.

## Invariants and gotchas

- Blind data plane: never inspect relayed UDP payloads or peer signaling JSON payloads.
- Fail closed: TURN `ALLOCATE` returns `403` when `TURN_SECRET` is unset; `/admin*` returns `404` when admin credentials are unset or `MODE!=all`.
- Constant-time auth via SHA-256 + `subtle::ConstantTimeEq` (`ct_eq_secret`); never log credentials or tokens.
- Pure-Rust / musl-clean static linking (`rustls` with `ring`, zero OpenSSL, zero `aws-lc-rs`, zero dynamic libs).
- Non-root `USER 10001:10001` inside `FROM scratch` with `/etc/ssl/certs/ca-certificates.crt` for outbound `wss://`.
- No `.github/workflows/docker-publish.yml` yet (deferred by owner request).

## Applies

- `icm/_rules/05-security-and-secrets.md` — fail-closed auth, constant-time checks, no secret logging
- `icm/_rules/07-file-size-and-boundaries.md` — every source file `<= 500` lines
- `icm/_rules/11-stack-adapters.md` — Docker build/test commands

## Deep docs

- [`README.md`](README.md) — deployment modes, environment variables, Caddy setup, and build/push commands
