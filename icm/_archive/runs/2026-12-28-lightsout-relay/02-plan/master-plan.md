# Master plan — lightsout-relay static Rust micro-server

- Run slug: `lightsout-relay` (the archive folder becomes `icm/_archive/runs/2026-12-28-lightsout-relay/`)
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: auto-approved 2026-12-28

## Goal

Build `lightsout-relay` (`relay/`), a single-binary static Rust STUN/TURN relay and WebSocket signaling micro-server with a fail-closed embedded admin dashboard in `MODE=all`, package it into a `FROM scratch` Docker image, push publicly to `fayalrafa/lightsout-relay` with page metadata, sync Lightsout docs/`site/`, and push to `main` without a new CI workflow.

## Inputs read

- `AGENTS.md`, `CONTEXT.md`, `site/CONTEXT.md`
- `icm/_rules/00-invariants.md`, `icm/_rules/01-change-pipeline.md`, `icm/_rules/02-auto-plan.md`, `icm/_rules/03-docs-and-context-sync.md`, `icm/_rules/07-file-size-and-boundaries.md`, `icm/_rules/08-git-and-release.md`, `icm/_rules/11-stack-adapters.md`, `icm/_rules/13-design-language.md`
- `web/tokens.css`, `site/index.html`, `site/features.html`, `icm/docs/features.md`, `icm/docs/site-coverage.json`

## Slice checklist

- [x] Slice 1 — Scaffold relay crate core modules (`Cargo.toml`, `config`, `metrics`, `logbuf`, `registry`)
- [x] Slice 2 — Implement blind STUN/TURN data plane (`stun_wire`, `turn`)
- [x] Slice 3 — Implement signaling WS, relay client, fail-closed admin UI, `lib`/`main` and tests
- [x] Slice 4 — Add `FROM scratch` Dockerfile, `.dockerignore`, `README.md`, build, verify and smoke test
- [x] Slice 5 — Context Sync, `site/` update, ICM archive, and full workspace checks

## Slice 1 — Scaffold relay crate core modules

**Files and symbols:** `relay/Cargo.toml`, `relay/src/config.rs`, `relay/src/metrics.rs`, `relay/src/logbuf.rs`, `relay/src/registry.rs`.
**Verification:** Compiled and tested in Slice 4 via `docker build --target test -f relay/Dockerfile relay`.
**Line cap:** Each file `<= 500` lines.

## Slice 2 — Implement blind STUN/TURN data plane

**Files and symbols:** `relay/src/stun_wire.rs`, `relay/src/turn.rs`.
**Verification:** Compiled and tested in Slice 4 via `docker build --target test -f relay/Dockerfile relay`.
**Line cap:** Each file `<= 500` lines.

## Slice 3 — Implement signaling WS, relay client, fail-closed admin UI, `lib`/`main` and tests

**Files and symbols:** `relay/src/signal.rs`, `relay/src/relay_client.rs`, `relay/src/admin.rs`, `relay/src/admin_ui.html`, `relay/src/lib.rs`, `relay/src/main.rs`, `relay/tests/integration.rs`.
**Verification:** Compiled and tested in Slice 4 via `docker build --target test -f relay/Dockerfile relay`.
**Line cap:** Each file `<= 500` lines.

## Slice 4 — Add `FROM scratch` Dockerfile, `.dockerignore`, `README.md`, build, verify and smoke test

**Files and symbols:** `relay/.dockerignore`, `relay/Dockerfile`, `relay/README.md`.
**Verification:** `docker build --target test -f relay/Dockerfile relay`, `docker build -t fayalrafa/lightsout-relay:0.1.0 -t fayalrafa/lightsout-relay:latest -f relay/Dockerfile relay`, fail-closed + auth + STUN + API smoke tests.

## Slice 5 — Context Sync, `site/` update, ICM archive, and full workspace checks

**Files and symbols:** `relay/CONTEXT.md`, `.gitignore`, `icm/_tools/check_caps.py`, `CONTEXT.md`, `AGENTS.md`, `icm/_rules/11-stack-adapters.md`, `icm/docs/features.md`, `icm/docs/features/devices.md`, `icm/docs/site-coverage.json`, `site/index.html`, `site/features.html`, `icm/docs/history.md`.
**Verification:** `links.py`, `check_caps.py`, `check_icm.py --require-clean-specs`, `tests/*.test.mjs`, `check_ui.py`.

## Final gated step

- [x] Push `fayalrafa/lightsout-relay:0.1.0` and `:latest` to Docker Hub, update Hub description/README, commit and push to `main` (explicitly requested by user).

## Risks

- `tokio-tungstenite` + `rustls` static musl build must avoid `aws-lc-rs`/OpenSSL.
- `site/index.html` and `AGENTS.md` sit near their caps (`500` and `< 60` lines).
- Docker Hub stored credential scope for repository metadata `PATCH`.
