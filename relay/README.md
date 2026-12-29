# lightsout-relay

Ultra-minimal, fully static Rust STUN/TURN relay and WebSocket signaling micro-server for [Lightsout](https://faycalrafa.github.io/ghostdesk/), packaged in a `FROM scratch` container image running as non-root UID/GID `10001:10001`.

**Docker Hub:** [`fayalrafa/lightsout-relay`](https://hub.docker.com/r/fayalrafa/lightsout-relay)  
**Source:** [`faycalrafa/ghostdesk/relay`](https://github.com/faycalrafa/ghostdesk/tree/main/relay)  
**License:** `AGPL-3.0-only`

## Quick Start

Pull the public image:

```bash
docker pull fayalrafa/lightsout-relay:latest
```

### `MODE=all` (default) — Signaling + STUN/TURN + embedded `/admin` dashboard

```bash
docker run -d --name lightsout-relay \
  --restart unless-stopped \
  -e MODE=all \
  -e TURN_SECRET="replace-with-long-random-secret" \
  -e NODE_PUBLIC_IP="203.0.113.10" \
  -e NODE_REGION="eu-west" \
  -e ADMIN_TOKEN="replace-with-strong-admin-token" \
  -p 8080:8080 \
  -p 3478:3478/udp \
  fayalrafa/lightsout-relay:latest
```

- Health check: `GET /healthz`
- WebSocket signaling: `ws://<host>:8080/ws` (alias: `/signal`)
- Candidate discovery API: `GET /api/nodes/discover?lat=48.85&lon=2.35&region=eu-west&limit=5`
- Admin dashboard (fail closed if neither `ADMIN_TOKEN` nor `ADMIN_USER`+`ADMIN_PASS` is set): `http://<host>:8080/admin`

### Public master (`MODE=all` with open nodes & caching)

```bash
docker run -d --name lightsout-master \
  --restart unless-stopped \
  -e MODE=all \
  -e MASTER_ID="eu-west-1" \
  -e OPEN_NODES=1 \
  -e TRUST_PROXY=1 \
  -e CACHE_DIR=/data \
  -e CACHE_LIMIT_MB=200 \
  -e TURN_SECRET="replace-with-long-random-secret" \
  -e NODE_PUBLIC_IP="203.0.113.10" \
  -e NODE_REGION="eu-west" \
  -e ADMIN_TOKEN="replace-with-strong-admin-token" \
  -v lightsout-cache:/data \
  -e RELAY_PORT_MIN=49160 \
  -e RELAY_PORT_MAX=49415 \
  -p 127.0.0.1:8080:8080 \
  -p 3478:3478/udp \
  -p 49160-49415:49160-49415/udp \
  fayalrafa/lightsout-relay:0.2.0
```

Port 8080 is bound to the server itself: with `TRUST_PROXY=1` only the TLS proxy may reach it. Open TCP 80 and 443 for the proxy, and UDP 3478 and 49160 to 49415 (one port for each of the 256 allocations).

Operators see cached job count, cache storage usage, active job index entries, node capabilities, and per-node challenge reliability inside `/admin` (`/admin/api/stats` and `/admin/api/nodes`). Job files stored under `CACHE_DIR` are opaque encrypted blobs kept up to 48 hours and deleted on delivery receipts (`drop`).

To list a public master in [`masters.json`](masters.json), open a pull request adding an entry with `id`, `signal_url` (`wss://...`), `api_url` (`https://...`), `region`, and optional `lat`/`lon` (at most 32 entries, validated by R16).

### `MODE=relay` — Blind STUN/TURN edge node registering to `SIGNAL_URL`

Does **not** expose `/admin` or an HTTP listener. Connects outbound via `ws://` or `wss://` (uses embedded `/etc/ssl/certs/ca-certificates.crt` with `rustls` + `ring`).

```bash
docker run -d --name lightsout-relay-edge \
  --restart unless-stopped \
  -e MODE=relay \
  -e SIGNAL_URL="wss://signal.yourdomain.com/ws" \
  -e SIGNAL_AUTH_TOKEN="optional-shared-signal-token" \
  -e TURN_SECRET="replace-with-long-random-secret" \
  -e NODE_PUBLIC_IP="198.51.100.20" \
  -e NODE_REGION="us-east" \
  -e NODE_LAT="40.7128" \
  -e NODE_LON="-74.0060" \
  -p 3478:3478/udp \
  fayalrafa/lightsout-relay:latest
```

### `MODE=signal` — Control plane only (no UDP relay, no `/admin` dashboard)

```bash
docker run -d --name lightsout-signal \
  --restart unless-stopped \
  -e MODE=signal \
  -e SIGNAL_AUTH_TOKEN="optional-shared-signal-token" \
  -p 8080:8080 \
  fayalrafa/lightsout-relay:latest
```

## Environment Variables

| Variable | Default | Description |
|---|---|---|
| `MODE` | `all` | `all` (signal + relay + optional `/admin`), `relay`, `signal`, or `edge` (stdin/stdout STUN/TURN helper) |
| `PORT` | `8080` | TCP port for HTTP/WebSocket control plane (`MODE=all\|signal`) |
| `STUN_PORT` | `3478` | UDP port for STUN/TURN data plane (`MODE=all\|relay\|edge`) |
| `TURN_SECRET` | unset | Shared secret for short-lived HMAC-SHA1 TURN REST credentials (`<expiry_unix>[:label]`). If unset, TURN allocations fail closed (`403`) while STUN stays enabled; a public master (`OPEN_NODES=1` with `NODE_PUBLIC_IP`) still relays for clients that it gave credentials itself |
| `TURN_REALM` | `lightsout` | TURN authentication realm |
| `TURN_MAX_ALLOCATIONS` | `256` | Maximum concurrent TURN allocations (`1..65536`) |
| `TURN_ALLOC_TTL_SECS` | `600` | Maximum TURN allocation lifetime in seconds (`60..3600`) |
| `RELAY_PORT_MIN` / `RELAY_PORT_MAX` | unset | Optional UDP allocation port range (both or neither, `1024 <= min <= max`) |
| `SIGNAL_URL` | unset | Required in `MODE=relay` (`ws://` or `wss://` endpoint; `turn` capability and `turn_secret` are advertised only over `wss://`) |
| `SIGNAL_AUTH_TOKEN` | unset | Optional shared secret required for operator node `register`/`heartbeat`/`unregister` |
| `MASTER_ID` | `NODE_ID` | Master identifier signed in R16 device proof handshakes |
| `OPEN_NODES` | unset | Set to `1` to allow proved devices to register as relay/cache nodes when `SIGNAL_AUTH_TOKEN` is set |
| `TRUST_PROXY` | unset | Set to `1` to read the client IP from the last entry of `X-Forwarded-For` |
| `ALLOW_PRIVATE_NODES` | unset | Test-only: set to `1` to accept private or RFC 5737 (`203.0.113.0/24`) node endpoints in isolated test networks |
| `CHALLENGE_SECS` | `60` | Base interval in seconds between R17 node challenges (`10..600`, jittered ±20 %) |
| `CACHE_DIR` | unset | Directory for on-disk sealed-job cache (`jobs/<job>`, `0600`). Unset disables caching; unwritable exits with code `2` |
| `CACHE_LIMIT_MB` | `200` | Total disk cap for `CACHE_DIR` in MiB (`50..10000`) |
| `NODE_ID` | random `lo-<hex>` | Identifier announced in node registry |
| `NODE_PUBLIC_IP` | unset | Public IPv4/IPv6 advertised in `XOR-RELAYED-ADDRESS` and registry |
| `NODE_REGION` | `default` | Region label used for discovery fallback matching |
| `NODE_LAT` / `NODE_LON` | unset | Optional coordinates for Haversine closest-node matching |
| `NODE_TTL_SECS` | `45` | Registry heartbeat TTL in seconds (`15..300`) |
| `HEARTBEAT_INTERVAL_SECS` | `15` | Heartbeat interval sent in `MODE=relay` (`5..120`) |
| `ADMIN_TOKEN` | unset | Bearer / `X-Admin-Token` secret for `/admin` (`MODE=all` only) |
| `ADMIN_USER` / `ADMIN_PASS` | unset | Optional HTTP Basic Auth credentials for `/admin` (`MODE=all` only) |

## Reverse Proxy (Caddy) & Firewall Note

Keep **TCP `8080`** behind Caddy for TLS termination (`wss://signal.yourdomain.com`), and expose **UDP `3478`** (plus your ephemeral relay UDP range) directly on the bare server IP for lowest-latency STUN/TURN forwarding:

```caddyfile
signal.yourdomain.com {
    # Optional: restrict /admin to your VPN or allowlisted IPs
    @admin path /admin /admin/*
    handle @admin {
        @blocked not remote_ip 100.64.0.0/10 127.0.0.1
        respond @blocked 403
        reverse_proxy 127.0.0.1:8080
    }
    reverse_proxy 127.0.0.1:8080
}
```

## Security Model

- **Blind data plane:** pure UDP packet forwarding with zero payload inspection.
- **Fail-closed TURN & Admin:** TURN `ALLOCATE` returns `403` without `TURN_SECRET`, except on a public master (`OPEN_NODES=1` with `NODE_PUBLIC_IP`), which gives proven devices one-hour credentials for its own relay; `/admin` is completely unmounted (`404`) when no admin credentials are configured or when `MODE!=all`.
- **Constant-time auth:** `ADMIN_TOKEN`, `ADMIN_USER`/`ADMIN_PASS`, `SIGNAL_AUTH_TOKEN`, TURN nonces, and `MESSAGE-INTEGRITY` use SHA-256/HMAC constant-time comparisons (`subtle::ConstantTimeEq`).
- **SSRF / pivot guard:** loopback, unspecified, multicast, and link-local peer addresses are rejected (`403`) in production.
- **Minimal attack surface:** `FROM scratch` image, static musl binary, no shell, no package manager, non-root `USER 10001:10001`, zero external CDN assets in `/admin`.

## Build, Test & Publish

```bash
# Log in to Docker Hub
docker login

# Run clippy, tests, and static linking check inside Docker
docker build --target test -f relay/Dockerfile relay

# Build local image and inspect size
docker build -t fayalrafa/lightsout-relay:0.2.0 -t fayalrafa/lightsout-relay:latest -f relay/Dockerfile relay
docker images fayalrafa/lightsout-relay

# Smoke test MODE=all locally
docker run --rm -e ADMIN_TOKEN=devsecret -e TURN_SECRET=devturn \
  -p 8080:8080 -p 3478:3478/udp fayalrafa/lightsout-relay:latest

curl -i http://127.0.0.1:8080/admin                                      # 401
curl -i -H "Authorization: Bearer devsecret" http://127.0.0.1:8080/admin # 200

# Push public tags
docker push fayalrafa/lightsout-relay:0.2.0
docker push fayalrafa/lightsout-relay:latest

# Optional multi-arch build & push (requires QEMU / arm64 builder)
docker buildx build --platform linux/amd64,linux/arm64 \
  -t fayalrafa/lightsout-relay:0.2.0 -t fayalrafa/lightsout-relay:latest \
  -f relay/Dockerfile --push relay
```
