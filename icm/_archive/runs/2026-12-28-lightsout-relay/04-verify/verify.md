# Verification — lightsout-relay

- **Docker build & test (`docker build --target test -f relay/Dockerfile relay`):** PASS — `cargo clippy --all-targets -- -D warnings` (0 warnings), `cargo test --target x86_64-unknown-linux-musl` (`6 passed; 0 failed`), `readelf -d` confirmed zero `(NEEDED)` shared libraries (fully static musl executable).
- **Final `FROM scratch` image:** `fayalrafa/lightsout-relay:0.1.0` and `:latest` — `4.14 MB` disk usage, `1.42 MB` compressed content size, `USER 10001:10001`, `/etc/ssl/certs/ca-certificates.crt` included for outbound `wss://`.
- **Live smoke tests:**
  - Fail-closed (`ADMIN_TOKEN` unset): `GET /healthz` → `200`, `GET /admin` → `404`.
  - Authenticated (`ADMIN_TOKEN=devsecret`, `TURN_SECRET=devturn`, `NODE_PUBLIC_IP=127.0.0.1`): `GET /admin` no auth → `401`, Bearer auth → `200`, UDP STUN Binding → `OK len=40`, `GET /admin/api/stats` → `200` (`rss_kib=2072`, `stun_requests=1`, `auth_failures=1`, `turn_auth_enabled=true`), `GET /admin/api/nodes` → `200`, `GET /admin/api/logs` → `200`, graceful `SIGTERM` stop.
- **Workspace checks:** `links.py` (0 broken), `check_caps.py` (0 violations), `check_ui.py` (`ok: true, count: 0`), `tests/*.test.mjs` (`174 pass, 0 fail`). `check_icm.py --require-clean-specs` run after archiving.

## Decisions made
- Docker Hub namespace is `fayalrafa` (confirmed from logged-in `docker info`), while GitHub is `faycalrafa`.
- No `.github/workflows/docker-publish.yml` added, per explicit user instruction.
- Lightsout app `VERSION` kept at `3.2.1` so no spurious desktop/Android app release triggers.
- Split `turn.rs` into `turn.rs` + `turn_handlers.rs` to comply with the 500-line file cap.
