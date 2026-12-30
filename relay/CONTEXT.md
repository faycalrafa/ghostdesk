# `relay/` — context

One job: ultra-minimal static Rust STUN/TURN relay and WebSocket signaling micro-server (`lightsout-relay`), packaged as a `FROM scratch` Docker image (`fayalrafa/lightsout-relay`).

## Public interfaces

- `MODE=all` (default): HTTP/WS control plane (`PORT`, default `8080`), TURN-over-WebSocket (`GET /relay`, R25), blind STUN/TURN UDP relay (`STUN_PORT`, default `3478`), and fail-closed embedded dashboard (`/admin`). `TCP_NODELAY` is set on the TCP listener.
- `PUBLIC_URL` (`https://host[:port]`, validated like R16 `api_url`): only when set does `welcome` include `"wss"` in `features` and `turn` for the server's own relay include `"wss":"wss://host[:port]/relay"`.
- `MODE=signal`: HTTP/WS control plane only (`GET /healthz`, `GET /ws`, `GET /signal`); `/admin` disabled. Legacy `join`, `signal`, `discover`, and `GET /api/nodes/discover` are removed.
- `MODE=relay`: blind STUN/TURN UDP relay + optional on-disk sealed-job cache (`CACHE_DIR`) + outbound WS/WSS client (`relay_client.rs`) handling `registered`/`holding`, R17 challenges (`TurnHooks` + cache recall), `evicted` backoff, and R19 `store*`/`fetch`/`drop`/`probe`; `turn` capability and `turn_secret` are sent only over `wss://`; defaults `Limits` role to `Role::Public` and wires `hooks.limits`. No HTTP listener or `/admin`.
- `MODE=edge`: stdin/stdout JSON-line STUN/TURN relay (`edge.rs`) with bounded `PortRange` (`ports.rs`), `expect`/`seen` probes, `open` probe ports, per-second `stats` with active flows and `month` bytes, and in-memory `Limits` (`Role::Public`, optional `mbit`/`month_gb`/`used` on `start`, defaulting to `base_config.max_mbit`, `200`, `0`); no HTTP listener or master connection; logs go to stderr.
- Admin API (`MODE=all` with `ADMIN_TOKEN` or `ADMIN_USER`+`ADMIN_PASS`): `GET /admin`, `/admin/api/stats` (includes `cache` and `index_jobs`), `/admin/api/nodes` (includes `capabilities`, `reliability`, `listed`), `/admin/api/logs?level=&limit=`.

## Data and state

- In-memory TTL node registry (`registry.rs`), atomic counters + hourly summary (`metrics.rs`: `allocations`, `refused`, `auth_failures`, `connections`, `bytes`) + `/proc/self/statm` & `stat` footprint, bounded 400-line JSON ring buffer (`logbuf.rs`), stateless HMAC-signed TURN nonces (`stun_wire.rs`), client identity & reply abstraction (`client.rs`: `ClientId`, `Reply`, `TunnelTx` with 256 KiB byte semaphore and mapped port 9), `/relay` WebSocket tunnel (`tunnel.rs`: binary frames `<= 1500` bytes, closes on text/oversize/10 s without accepted `Allocate`, counts toward per-IP limit, removes allocation on close), active relay allocations + `by_relay_port` in-memory loopback + flow tracking (`turn.rs`, `turn_auth.rs`, `turn_count.rs`, `turn_handlers.rs`), peer prefix/port enforcement (`peer_rules.rs`), optional UDP port range (`ports.rs`), edge stdin/stdout control loop (`edge.rs`). Zero config files or database required.
- Identity/proof verification & single-use 30 s handshake nonces (`identity.rs`), validated `masters.json` list and online peer watcher (`masters.rs`), WebSocket protocol messages + 4 MiB `Outbox` (`signal_msg.rs`), ephemeral in-memory knock hub (`posts.rs`: `listen`/`post`, at most 2 keys per connection, 8 listeners per key, 60 posts/min per mark, no storage/logging), per-connection signaling session state (`session.rs`), STUN/TURN active probes (`probe.rs`), reliability scoreboard & eviction backoff (`scores.rs`), background challenge scheduler (`challenge.rs`), per-connection client checks (`checks.rs`: `selftest`, `speed`, `turn`), sealed-job metadata index & router (`jobs.rs`, `job_route.rs`), and optional on-disk sealed-job cache store & handler (`cache.rs`, `cache_node.rs`, `jobs/<job>` with `0600` atomic `.new` rename, `CACHE_DIR`, `CACHE_LIMIT_MB`).

## Invariants and gotchas

- Blind data plane: never inspect relayed UDP payloads or peer signaling JSON payloads.
- Ephemeral knocks (`posts.rs`, R23): `listen`/`post` require `welcome`, forward `{"type":"posted","data"}` only when `Outbox::room` allows, and store, log, or expose nothing in `/admin`.
- Sealed jobs: the master keeps only the in-memory job index (`jobs.rs`, `job_route.rs`) and never retains job bytes unless it also runs as a node; each connection's outbound queue is bounded at 4 MiB (`Outbox`).
- Entry ownership: each registered node entry belongs to its WebSocket `conn_id`; other connections cannot overwrite (`node_id in use`), refresh (`heartbeat`), or remove (`unregister`) it. `turn_secret` is never returned in any API or WS message.
- Listing & eviction: nodes register `pending` (unlisted) until passing a live R17 challenge (cache: first valid recall). Three consecutive failures or `< 60 %` over `>= 5` results evicts the class with exponential backoff (10 min to 24 h, decaying after 24 h) keyed by both node id and IP.
- Device proof: R16 `hello`→`nonce`→`prove`→`welcome` uses single-use 30 s nonces and P-256 ECDSA over `master_id`; 32-hex node ids require proof matching the id. The signed id is `MASTER_ID` or `Config::host_id()`, made from `PUBLIC_URL` for a server added by its address (the same in `gd_login.c` and `Masters.kt`).
- Fail closed: TURN `ALLOCATE` returns `403` when `TURN_SECRET` is unset, except on a public master (`OPEN_NODES=1`, `NODE_PUBLIC_IP`), which hands out credentials for its own relay (`self_node.rs`); `/admin*` returns `404` when admin credentials are unset or `MODE!=all`.
- Constant-time auth via SHA-256 + `subtle::ConstantTimeEq` (`ct_eq_secret`); never log credentials or tokens.
- Peer safety (`peer_rules.rs`): refuses unspecified, loopback, link-local, RFC 1918 private, CGNAT (`100.64/10`), documentation, benchmark, multicast, reserved ranges, IPv6 ULA (`fc00::/7`), embedded IPv4 (`::ffff:`, `64:ff9b::/96`, `2002::/16`) judged by inner IPv4, ports `< 1024`, and `NODE_PUBLIC_IP` except living allocation ports served in memory (`Inside(port)`). Checked at `CreatePermission` (port 1024), `ChannelBind`, and every `SendIndication`/`ChannelData`. `ALLOW_PRIVATE_PEERS=1` lifts private/low-port blocks for isolated tests and exits `2` if `NODE_PUBLIC_IP` is public.
- Let in now: `Limits::follow` asks `AccessStore::mark_let_in` for each new allocation, since a credential lives longer than a permission.
- Allocation ownership: `Refresh`, `CreatePermission`, and `ChannelBind` require the allocation's credential key, or a renewed credential carrying the same non-empty hex mark (updating the stored key); otherwise `441 Wrong Credentials`.
- Log privacy: no client/relayed address, node id, or device id in log lines; `allocation created`, `auth failed`, and `node registered` are counters, and read/bind errors log `io::ErrorKind` only. Hourly summary line emits `{"allocations","refused","auth_failures","connections","bytes"}`.
- Pure-Rust / musl-clean static linking (`rustls` with `ring`, zero OpenSSL, zero `aws-lc-rs`, zero dynamic libs).
- Non-root `USER 10001:10001` inside `FROM scratch` with `/etc/ssl/certs/ca-certificates.crt` for outbound `wss://` and `/data` owned by `10001:10001`. Dockerfile detects target from `rustc -vV` and includes a `bin` stage holding only `/lightsout-relay`.
- `CACHE_DIR` must be writable (otherwise exits `2` with `CACHE_DIR is not writable`); job ids must be 64 lower-case hex; `full` never evicts existing jobs; `MODE=all` lists its own relay and cache without challenges.
- No `.github/workflows/docker-publish.yml` yet (deferred by owner request).

## Applies

- `icm/_rules/05-security-and-secrets.md` — fail-closed auth, constant-time checks, no secret logging
- `icm/_rules/07-file-size-and-boundaries.md` — every source file `<= 500` lines
- `icm/_rules/11-stack-adapters.md` — Docker build/test commands

## Deep docs

- [`DEPLOY.md`](DEPLOY.md) — the owner's guide, with `docker-compose.yml` and `Caddyfile`; `tests/guide.sh` runs it
- [`README.md`](README.md) — deployment modes, environment variables, Caddy setup, and build/push commands
