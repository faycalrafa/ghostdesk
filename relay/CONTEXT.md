# `relay/` — context

One job: ultra-minimal static Rust STUN/TURN relay and WebSocket signaling micro-server (`lightsout-relay`), packaged as a `FROM scratch` Docker image (`fayalrafa/lightsout-relay`).

## Public interfaces

- `MODE=all` (default): HTTP/WS control plane (`PORT`, default `8080`), blind STUN/TURN UDP relay (`STUN_PORT`, default `3478`), and fail-closed embedded dashboard (`/admin`).
- `MODE=signal`: HTTP/WS control plane only (`GET /healthz`, `GET /ws`, `GET /signal`, `GET /api/nodes/discover`); `/admin` disabled.
- `MODE=relay`: blind STUN/TURN UDP relay + optional on-disk sealed-job cache (`CACHE_DIR`) + outbound WS/WSS client (`relay_client.rs`) handling `registered`/`holding`, R17 challenges (`TurnHooks` + cache recall), `evicted` backoff, and R19 `store*`/`fetch`/`drop`/`probe`; `turn` capability and `turn_secret` are sent only over `wss://`. No HTTP listener or `/admin`.
- `MODE=edge`: stdin/stdout JSON-line STUN/TURN relay (`edge.rs`) with bounded `PortRange` (`ports.rs`), `expect`/`seen` probes, `open` probe ports, and per-second `stats` with active flows; no HTTP listener or master connection; logs go to stderr.
- Admin API (`MODE=all` with `ADMIN_TOKEN` or `ADMIN_USER`+`ADMIN_PASS`): `GET /admin`, `/admin/api/stats` (includes `cache` and `index_jobs`), `/admin/api/nodes` (includes `capabilities`, `reliability`, `listed`), `/admin/api/logs?level=&limit=`.

## Data and state

- In-memory TTL node registry (`registry.rs`), atomic counters + `/proc/self/statm` & `stat` footprint (`metrics.rs`), bounded 400-line JSON ring buffer (`logbuf.rs`), stateless HMAC-signed TURN nonces (`stun_wire.rs`), active UDP relay allocations + flow tracking (`turn.rs`, `turn_auth.rs`, `turn_handlers.rs`), optional UDP port range (`ports.rs`), edge stdin/stdout control loop (`edge.rs`). Zero config files or database required.
- Identity/proof verification & single-use 30 s handshake nonces (`identity.rs`), validated `masters.json` list and online peer watcher (`masters.rs`), WebSocket protocol messages + 4 MiB `Outbox` (`signal_msg.rs`), per-connection signaling session state (`session.rs`), STUN/TURN active probes (`probe.rs`), reliability scoreboard & eviction backoff (`scores.rs`), background challenge scheduler (`challenge.rs`), per-connection client checks (`checks.rs`: `selftest`, `speed`, `turn`), sealed-job metadata index & router (`jobs.rs`, `job_route.rs`), and optional on-disk sealed-job cache store & handler (`cache.rs`, `cache_node.rs`, `jobs/<job>` with `0600` atomic `.new` rename, `CACHE_DIR`, `CACHE_LIMIT_MB`).

## Invariants and gotchas

- Blind data plane: never inspect relayed UDP payloads or peer signaling JSON payloads.
- Sealed jobs: the master keeps only the in-memory job index (`jobs.rs`, `job_route.rs`) and never retains job bytes unless it also runs as a node; each connection's outbound queue is bounded at 4 MiB (`Outbox`).
- Entry ownership: each registered node entry belongs to its WebSocket `conn_id`; other connections cannot overwrite (`node_id in use`), refresh (`heartbeat`), or remove (`unregister`) it. `turn_secret` is never returned in any API or WS message.
- Listing & eviction: nodes register `pending` (unlisted) until passing a live R17 challenge (cache: first valid recall). Three consecutive failures or `< 60 %` over `>= 5` results evicts the class with exponential backoff (10 min to 24 h, decaying after 24 h) keyed by both node id and IP.
- Device proof: R16 `hello`→`nonce`→`prove`→`welcome` uses single-use 30 s nonces and P-256 ECDSA over `master_id`; 32-hex node ids require proof matching the id.
- Fail closed: TURN `ALLOCATE` returns `403` when `TURN_SECRET` is unset, except on a public master (`OPEN_NODES=1`, `NODE_PUBLIC_IP`), which hands out credentials for its own relay (`self_node.rs`); `/admin*` returns `404` when admin credentials are unset or `MODE!=all`.
- Constant-time auth via SHA-256 + `subtle::ConstantTimeEq` (`ct_eq_secret`); never log credentials or tokens.
- Pure-Rust / musl-clean static linking (`rustls` with `ring`, zero OpenSSL, zero `aws-lc-rs`, zero dynamic libs).
- Non-root `USER 10001:10001` inside `FROM scratch` with `/etc/ssl/certs/ca-certificates.crt` for outbound `wss://` and `/data` owned by `10001:10001`. Dockerfile detects target from `rustc -vV` and includes a `bin` stage holding only `/lightsout-relay`.
- `CACHE_DIR` must be writable (otherwise exits `2` with `CACHE_DIR is not writable`); job ids must be 64 lower-case hex; `full` never evicts existing jobs; `MODE=all` lists its own relay and cache without challenges.
- No `.github/workflows/docker-publish.yml` yet (deferred by owner request).

## Applies

- `icm/_rules/05-security-and-secrets.md` — fail-closed auth, constant-time checks, no secret logging
- `icm/_rules/07-file-size-and-boundaries.md` — every source file `<= 500` lines
- `icm/_rules/11-stack-adapters.md` — Docker build/test commands

## Deep docs

- [`README.md`](README.md) — deployment modes, environment variables, Caddy setup, and build/push commands
