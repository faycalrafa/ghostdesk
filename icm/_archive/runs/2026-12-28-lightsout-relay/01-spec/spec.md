# Specification — lightsout-relay static Rust micro-server

Status: auto-approved 2026-12-28 (user asked to build, push to Docker Hub, update page metadata, and push to `main` without CI)

## Goal

Add `relay/` containing `lightsout-relay` (`0.1.0`, `AGPL-3.0-only`), a minimal static Rust micro-server packaged as a `FROM scratch` container image (`fayalrafa/lightsout-relay:0.1.0` and `:latest`). It provides WebSocket signaling, TTL-based node discovery, blind STUN/TURN UDP relaying with short-lived HMAC-SHA1 REST credentials for CGNAT/4G fallback, and a fail-closed embedded dark admin dashboard in `MODE=all` only.

## Requirements

1. **Single binary with `MODE` switch (`all` default, `relay`, `signal`)**: configured strictly via env vars (`MODE`, `PORT`, `STUN_PORT`, `TURN_SECRET`, `TURN_REALM`, `TURN_MAX_ALLOCATIONS`, `TURN_ALLOC_TTL_SECS`, `SIGNAL_URL`, `SIGNAL_AUTH_TOKEN`, `NODE_ID`, `NODE_PUBLIC_IP`, `NODE_REGION`, `NODE_LAT`, `NODE_LON`, `NODE_TTL_SECS`, `HEARTBEAT_INTERVAL_SECS`, `ADMIN_TOKEN`, `ADMIN_USER`, `ADMIN_PASS`).
2. **Control plane (TCP `8080`, `MODE=all|signal`)**: `GET /healthz`, WebSocket `/ws` (and `/signal` alias), `GET /api/nodes/discover`. In-memory node registry with TTL expiration (default 45s) and Haversine/region matching returning top 3–5 bare `IP:port` endpoints. Blind peer signaling JSON forwarding. Optional `SIGNAL_AUTH_TOKEN` checked in constant time.
3. **Data plane (UDP `3478`, `MODE=all|relay`)**: RFC 5389 STUN Binding with `XOR-MAPPED-ADDRESS` + `FINGERPRINT`; RFC 5766 TURN Allocate/Refresh/CreatePermission/ChannelBind/SendIndication/ChannelData using short-lived HMAC-SHA1 REST credentials (fail-closed `403` when `TURN_SECRET` is empty). Blind forwarding with zero payload inspection. Loopback/unspecified/multicast/link-local peer blocking in production. Atomic counters and graceful `SIGINT`/`SIGTERM`.
4. **Relay client (`MODE=relay`)**: Outbound `ws://`/`wss://` client using `tokio-tungstenite` + `rustls` (`ring` + native CA roots) registering and sending heartbeats with live allocation counts, exponential backoff reconnect, and `unregister` on shutdown.
5. **Embedded admin dashboard (`MODE=all` only)**: Mounted under `/admin` (`/admin`, `/admin/api/stats`, `/admin/api/nodes`, `/admin/api/logs`) strictly when `ADMIN_TOKEN` or both `ADMIN_USER`+`ADMIN_PASS` are set; fails closed (`404`) otherwise with a startup log note. Constant-time SHA-256 comparison (`subtle::ConstantTimeEq`). Zero external CDN assets, zero Node.js; Linear/Obsidian Dark styling matching `web/tokens.css`. Displays node table, uptime, `/proc/self/statm` & `stat` memory/CPU, STUN/TURN counters, auth failures, errors, and filterable ring-buffer logs (400 entries).
6. **Container & distribution**: Multi-stage `FROM scratch` Dockerfile (`rust:1.86-alpine`, static musl binary, `/etc/ssl/certs/ca-certificates.crt`, `USER 10001:10001`, exec entrypoint), `.dockerignore`, concise `relay/README.md`, pushed publicly to `fayalrafa/lightsout-relay:0.1.0` and `:latest` with short description and full README on Docker Hub.
7. **Repo integration & site sync**: No CI workflow for `lightsout-relay` (per explicit request). Update `AGENTS.md`, `CONTEXT.md`, `icm/_rules/11-stack-adapters.md`, `icm/docs/features.md`, `icm/docs/features/devices.md`, `icm/docs/site-coverage.json`, `site/index.html`, `site/features.html`, `icm/docs/history.md`, `.gitignore`, and `icm/_tools/check_caps.py`. Leave Lightsout app `VERSION` at `3.2.1`.

## Edge cases

- Missing admin credentials in `MODE=all` → `/admin*` returns `404` and startup logs a note.
- `MODE=signal` with `ADMIN_TOKEN` set → `/admin*` still returns `404`.
- Missing/invalid Bearer or Basic auth → `401` with `WWW-Authenticate`, increments `auth_failures`, logs `WARN` without credentials.
- Empty `TURN_SECRET` → TURN `ALLOCATE` returns `403` (fail closed), STUN Binding still works.
- Expired or forged TURN REST HMAC credentials or stale nonce → `401`/`438`, increments `auth_failures`.
- Peer address is loopback/unspecified/multicast/link-local → rejected with `403` in production.
- Node registry TTL expiry → pruned automatically and excluded from discovery and admin API.
- `SIGTERM`/`SIGINT` → graceful HTTP/UDP/relay-client shutdown.

## Out of scope

- GitHub Actions CI workflow (`.github/workflows/docker-publish.yml`) — explicitly deferred by owner.
- Changes to Lightsout C/Kotlin/Electron/Web runtime code or `VERSION` bump (`3.2.1`).
- TLS termination inside `lightsout-relay` (handled by Caddy/reverse proxy).
- Multi-arch ARM64 build push from this host (no ARM64 binfmt/QEMU; documented in `relay/README.md`).

## Acceptance

- `docker build --target test -f relay/Dockerfile relay` exits 0 (`cargo clippy --all-targets -- -D warnings`, `cargo test`, static `ldd` check).
- `FROM scratch` image builds cleanly and passes fail-closed (`404`), auth (`401`/`200`), real UDP STUN binding, and `/admin/api/{stats,nodes,logs}` smoke tests.
- `fayalrafa/lightsout-relay:0.1.0` and `:latest` pushed to Docker Hub with description and README updated.
- `links.py`, `check_caps.py`, `check_icm.py --require-clean-specs`, `check_ui.py`, and `tests/*.test.mjs` all pass.
- Committed and pushed to `main` with existing CI and Pages runs green.
