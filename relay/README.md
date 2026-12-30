# lightsout-relay

**To run your own server, follow [`DEPLOY.md`](DEPLOY.md).** This page is the reference.

> **Do not put version 0.2.0 or older on a public address.** It passes packets to private addresses beside the server, lets in every device that proves a key, and has no limit for a device.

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
  -e SETUP_CODE="replace-with-16-or-more-characters" \
  -e CACHE_DIR=/data -v lightsout-relay:/data \
  -p 8080:8080 \
  -p 3478:3478/udp \
  fayalrafa/lightsout-relay:latest
```

`CACHE_DIR` is needed since 0.3.0 with `ACCESS=owner` or `invite`: the server remembers there who is let in. Without it, it does not start.

- Health check: `GET /healthz`
- WebSocket signaling: `ws://<host>:8080/ws` (alias: `/signal`)
- Candidate discovery API: `GET /api/nodes/discover?lat=48.85&lon=2.35&region=eu-west&limit=5`
- Admin dashboard (fail closed if neither `ADMIN_TOKEN` nor `ADMIN_USER`+`ADMIN_PASS` is set): `http://<host>:8080/admin`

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
  -e CACHE_DIR=/data -v lightsout-relay:/data \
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
| `ACCESS` | `owner` | Who is let in: `owner` (the owner's devices and friends), `invite` (also whoever has an invitation), `public` (every device) |
| `SETUP_CODE` | unset | The first device that enters with it owns the server; works once |
| `PUBLIC_URL` | unset | `https://host[:port]` as devices reach it; turns on the relay over port 443 (`/relay`) |
| `ALLOW_PRIVATE_PEERS` | unset | Test-only: `1` lets the relay send to private addresses and low ports; refuses to start with a public `NODE_PUBLIC_IP` |
| `DEVICE_MBIT` / `PUBLIC_DEVICE_MBIT` | `20` / `4` | Speed of a device in each direction; the second for `ACCESS=public` |
| `DEVICE_MONTH_GB` / `PUBLIC_DEVICE_MONTH_GB` | `50` / `5` | Traffic of a device in a month (UTC) |
| `DEVICE_ALLOCATIONS` / `PUBLIC_DEVICE_ALLOCATIONS` | `8` / `4` | Relay connections of a device at once |
| `DEVICE_CONNECTIONS` / `PUBLIC_DEVICE_CONNECTIONS` | `3` / `2` | Connections of a device to `/ws` and `/relay` at once |
| `MONTH_GB` | `500` | Traffic of the whole server in a month |
| `MAX_MBIT` | `200` | Speed of the whole server |
| `MASTER_ID` | `NODE_ID` | Master identifier signed in R16 device proof handshakes |
| `OPEN_NODES` | unset | Set to `1` to allow proved devices to register as relay/cache nodes when `SIGNAL_AUTH_TOKEN` is set |
| `TRUST_PROXY` | unset | Set to `1` to read the client IP from the last entry of `X-Forwarded-For` |
| `ALLOW_PRIVATE_NODES` | unset | Test-only: set to `1` to accept private or RFC 5737 (`203.0.113.0/24`) node endpoints in isolated test networks |
| `CHALLENGE_SECS` | `60` | Base interval in seconds between R17 node challenges (`10..600`, jittered ±20 %) |
| `CACHE_DIR` | unset | Directory for on-disk sealed-job cache (`jobs/<job>`, `0600`). Needed with `ACCESS=owner` and `invite`; unset disables caching; unwritable exits with code `2` |
| `CACHE_LIMIT_MB` | `200` | Total disk cap for `CACHE_DIR` in MiB (`50..10000`) |
| `NODE_ID` | random `lo-<hex>` | Identifier announced in node registry |
| `NODE_PUBLIC_IP` | unset | Public IPv4/IPv6 advertised in `XOR-RELAYED-ADDRESS` and registry |
| `NODE_REGION` | `default` | Region label used for discovery fallback matching |
| `NODE_LAT` / `NODE_LON` | unset | Optional coordinates for Haversine closest-node matching |
| `NODE_TTL_SECS` | `45` | Registry heartbeat TTL in seconds (`15..300`) |
| `HEARTBEAT_INTERVAL_SECS` | `15` | Heartbeat interval sent in `MODE=relay` (`5..120`) |
| `ADMIN_TOKEN` | unset | Bearer / `X-Admin-Token` secret for `/admin` (`MODE=all` only) |
| `ADMIN_USER` / `ADMIN_PASS` | unset | Optional HTTP Basic Auth credentials for `/admin` (`MODE=all` only) |

## Certificate and firewall

The program speaks plain HTTP on TCP `8080`: only a web server on the same machine may reach it. [`docker-compose.yml`](docker-compose.yml) and [`Caddyfile`](Caddyfile) do that with Caddy, and [`DEPLOY.md`](DEPLOY.md) lists the ports.

## Security Model

- **Blind data plane:** pure UDP packet forwarding with zero payload inspection.
- **Fail-closed TURN & Admin:** TURN `ALLOCATE` returns `403` without `TURN_SECRET`, except on a public master (`OPEN_NODES=1` with `NODE_PUBLIC_IP`), which gives proven devices one-hour credentials for its own relay; `/admin` is completely unmounted (`404`) when no admin credentials are configured or when `MODE!=all`.
- **Constant-time auth:** `ADMIN_TOKEN`, `ADMIN_USER`/`ADMIN_PASS`, `SIGNAL_AUTH_TOKEN`, TURN nonces, and `MESSAGE-INTEGRITY` use SHA-256/HMAC constant-time comparisons (`subtle::ConstantTimeEq`).
- **SSRF / pivot guard:** private, loopback, link-local, CGNAT, documentation, multicast and reserved peer addresses, ports below 1024 and the server's own address (except living allocations) are refused (`403`).
- **Minimal attack surface:** `FROM scratch` image, static musl binary, no shell, no package manager, non-root `USER 10001:10001`, zero external CDN assets in `/admin`.

## Build, Test & Publish

```bash
# Log in to Docker Hub
docker login

# Run clippy, tests, and static linking check inside Docker
docker build --target test -f relay/Dockerfile relay

# Build local image and inspect size
docker build -t fayalrafa/lightsout-relay:0.3.0 -t fayalrafa/lightsout-relay:latest -f relay/Dockerfile relay
docker images fayalrafa/lightsout-relay

# Smoke test MODE=all locally
docker run --rm -e ADMIN_TOKEN=devsecret -e TURN_SECRET=devturn \
  -e CACHE_DIR=/data --tmpfs /data:uid=10001,gid=10001 \
  -p 8080:8080 -p 3478:3478/udp fayalrafa/lightsout-relay:latest

curl -i http://127.0.0.1:8080/admin                                      # 401
curl -i -H "Authorization: Bearer devsecret" http://127.0.0.1:8080/admin # 200

# Push public tags
docker push fayalrafa/lightsout-relay:0.3.0
docker push fayalrafa/lightsout-relay:latest

# Optional multi-arch build & push (requires QEMU / arm64 builder)
docker buildx build --platform linux/amd64,linux/arm64 \
  -t fayalrafa/lightsout-relay:0.3.0 -t fayalrafa/lightsout-relay:latest \
  -f relay/Dockerfile --push relay
```
