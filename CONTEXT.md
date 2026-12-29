# Lightsout — workspace map

One job: route the workspace. It stores no rule text and does not restate the pipeline.

## The pipeline

Stage map: [`icm/specs/CONTEXT.md`](icm/specs/CONTEXT.md). Gates, stop rules, slice execution, and
human escalation: [`icm/_rules/01-change-pipeline.md`](icm/_rules/01-change-pipeline.md).

## Factory vs product

- Factory (stable): `icm/_rules/`, `icm/_templates/`, `icm/_tools/`, `icm/setup/`,
  `icm/docs/`, and every source-root `CONTEXT.md`.
- Product (per run): the single active run in `icm/specs/*/output/`, the source changes it produces,
  and its line in `icm/docs/history.md`. Finished runs move to `icm/_archive/runs/`.

## Status on disk

A stage is complete when its `output/` holds its artifact and any `check.md` there has first
line exactly `pass`. A failed check starts with `fail: <reason>` and stops the run. A `.gitkeep` is not an
artifact. Empty `icm/specs/*/output/` folders mean there is no active run.

## Source modules

| Root | Contract | One job |
|---|---|---|
| `tailrtc/` | `tailrtc/CONTEXT.md` | Pure-C11 WebRTC/ICE/DTLS/SRTP/SCTP media & data transport |
| `shared/` | `shared/CONTEXT.md` | Shared pure-C11 codecs/utilities (`TailOpus`, `MiniQr`, transfer pacer) |
| `linux/` | `linux/CONTEXT.md` | Linux Wayland host, headless CLI, power/session/unlock, Hub UI, `.deb` packaging |
| `windows/` | `windows/CONTEXT.md` | Native Win32/Direct2D host and Linear/Obsidian Dark control panel |
| `web/` | `web/CONTEXT.md` | Zero-framework ESM browser viewer (Linear/Obsidian Dark UI) |
| `android/` | `android/CONTEXT.md` | Native Kotlin/Compose companion app (QR pair, saved hosts, share, clipboard bridge) |
| `scripts/` | `scripts/CONTEXT.md` | Asset minifier, local `.deb` builder, and release helpers |
| `relay/` | `relay/CONTEXT.md` | Static Rust STUN/TURN, WS master, caching node & `edge` relay (`fayalrafa/lightsout-relay`) |
| `site/` | `site/CONTEXT.md` | Single-page GitHub Pages landing site (Tailwind + Font Awesome) |
| `tests/` | `tests/CONTEXT.md` | JS unit tests, web smoke tests, and Linux/Windows integration tests |

Add a `CONTEXT.md` to any new source root from `icm/_templates/module-CONTEXT.md`, and add one row
here and in `AGENTS.md`.

## Links

- Entry and routing: [`AGENTS.md`](AGENTS.md)
- ICM workspace: [`icm/CONTEXT.md`](icm/CONTEXT.md)
- Invariants: [`icm/_rules/00-invariants.md`](icm/_rules/00-invariants.md)
- Stack adapters: [`icm/_rules/11-stack-adapters.md`](icm/_rules/11-stack-adapters.md)
- Documentation shelf: [`icm/docs/CONTEXT.md`](icm/docs/CONTEXT.md)
- Roadmap & TODOs: [`icm/docs/roadmap-todos.md`](icm/docs/roadmap-todos.md)
- Change ledger: [`icm/docs/history.md`](icm/docs/history.md)
- Run archive: [`icm/_archive/runs/INDEX.md`](icm/_archive/runs/INDEX.md)
- Workspace tools: [`icm/_tools/README.md`](icm/_tools/README.md)
