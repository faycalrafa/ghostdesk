Create a minimal, production-ready Rust project named `lightsout-relay` that compiles into a fully static Linux binary and packages into an ultra-minimal Docker container (`FROM scratch`), push it publicly to Docker Hub (`fayalrafa/lightsout-relay`), push the code to `main` without writing a CI workflow for it for now, and set a proper name and description on the Docker Hub page once done.

Requirements:
- One binary controlled via environment variables with `MODE=all` (default), `MODE=relay`, and `MODE=signal`.
- `MODE=all`: WebSocket signaling/node registry, STUN, authenticated TURN relay, and a tiny auth-protected embedded admin dashboard (`/admin`).
- `MODE=relay`: blind STUN/TURN UDP forwarder registering via WebSocket heartbeat with `SIGNAL_URL`; no dashboard.
- `MODE=signal`: control plane only (WebSocket signaling, node registry, TTL expiration, distance/GeoIP-based relay matching); no dashboard.
- Control plane on TCP `8080` (behind Caddy/reverse proxy for `wss://`), in-memory node registry with TTL expiry, returning top 3–5 closest candidate endpoints as bare `IP:port`.
- Data plane on UDP `3478` (`0.0.0.0`), STUN binding + HMAC/REST-auth TURN relay (blind packet forwarding), atomic counters, graceful `SIGINT`/`SIGTERM`.
- Embedded admin dashboard under `/admin` (`/admin/api/stats`, `/admin/api/nodes`, `/admin/api/logs`) in `MODE=all` only; zero external CDN assets, zero Node.js; protected by `ADMIN_TOKEN` (and optional `ADMIN_USER`/`ADMIN_PASS` Basic Auth) with constant-time comparison; fail closed (completely disabled) if no admin credentials are set.
- Pure-Rust deps (no OpenSSL/dynamic C deps), all source files under 500 lines, size-optimized `[profile.release]`.
- Multi-stage `FROM scratch` Dockerfile with non-root numeric UID/GID `10001:10001`, `/etc/ssl/certs/ca-certificates.crt` for outbound `wss://`, exec-form entrypoint, `.dockerignore`, and concise `README.md`.
- Do NOT write `.github/workflows/docker-publish.yml` for now.
- Update Lightsout `site/` and docs for the new feature, push to Docker Hub with proper description/README, and push to `main`.
