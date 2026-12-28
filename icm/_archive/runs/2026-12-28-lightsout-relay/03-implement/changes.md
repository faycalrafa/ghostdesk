# Changes — lightsout-relay

## Slice 1 — Scaffold relay crate core modules
- Created `relay/Cargo.toml`, `relay/src/config.rs`, `relay/src/metrics.rs`, `relay/src/logbuf.rs`, `relay/src/registry.rs`.
- Pure-Rust/musl-clean dependencies (`rustls` with `ring`, zero OpenSSL/`aws-lc-rs`), size-optimized release profile (`opt-level = "z"`, `lto = true`, `codegen-units = 1`, `panic = "abort"`, `strip = true`).

## Slice 2 — Implement blind STUN/TURN data plane
- Created `relay/src/stun_wire.rs`, `relay/src/turn.rs`, and split request handlers into `relay/src/turn_handlers.rs` to stay under the 500-line cap (`turn.rs` 212 lines, `turn_handlers.rs` 484 lines).
- Deviation handled cleanly: split `turn.rs` (711 lines) into `turn.rs` + `turn_handlers.rs`. Fixed 1 clippy lint (`nonminimal_bool`) in `turn_handlers.rs`.

## Slice 3 — Implement signaling WS, relay client, fail-closed admin UI, `lib`/`main` and tests
- Created `relay/src/signal.rs`, `relay/src/relay_client.rs`, `relay/src/admin.rs`, `relay/src/admin_ui.html`, `relay/src/lib.rs`, `relay/src/main.rs`, `relay/tests/integration.rs`.
- Suppressed intentional `rustls::crypto::ring::default_provider` deprecation warning in `main.rs` so `clippy -D warnings` passes cleanly.
- Updated `admin_auth_token_and_basic_enforcement` WARN log count assertion from `1` to `3` (reflects the 2 preceding unauthorized WARN logs plus `"hello warn"`).

## Slice 4 — Add `FROM scratch` Dockerfile, `.dockerignore`, `README.md`, build, verify and smoke test
- Created `relay/.dockerignore`, `relay/Dockerfile`, `relay/README.md` (no `.github/workflows/docker-publish.yml` per explicit owner request).
- Built `fayalrafa/lightsout-relay:0.1.0` and `:latest` (`4.14 MB` disk usage, `1.42 MB` compressed content size). Verified zero ELF `(NEEDED)` entries, `clippy -D warnings`, 6/6 integration tests, and live fail-closed/auth/STUN/API smoke tests (`2.0 MiB` RSS).

## Slice 5 — Context Sync, `site/` update, ICM archive, and full workspace checks
- Created `relay/CONTEXT.md`; updated `.gitignore`, `icm/_tools/check_caps.py`, `CONTEXT.md`, `AGENTS.md`, `icm/_rules/11-stack-adapters.md`, `icm/docs/features.md`, `icm/docs/features/devices.md`, `icm/docs/site-coverage.json`, `site/index.html` (477 lines), `site/features.html`, `icm/docs/history.md`.
