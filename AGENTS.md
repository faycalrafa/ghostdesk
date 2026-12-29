# Lightsout

Lightweight native P2P remote desktop host (Linux primary, Windows secondary) built by Faycal Rafa with Linear/Obsidian Dark UI, screen-off virtual sessions, 720p30/60 iGPU/CPU game streaming, and `.deb` packaging.

## Start here

- **New request:** route by task below; a stage reads only its own `CONTEXT.md` and declared inputs. **Plan request** (*"plan"*, *"start by planning"*, etc.): write spec + fine-grained master plan, stop, and remind the user to switch to an execute model (`icm/_rules/02-auto-plan.md` §6).
- **`continue`:** find the active run in `icm/specs/` — the first stage whose output is missing, unapproved, or not `pass`, or the first `- [ ]` slice in `icm/specs/02-plan/output/master-plan.md` — then load ONLY that stage's `CONTEXT.md` and declared inputs, and execute it. No active run → say so and stop.
- **`auto-proceed`:** run full `01-spec → 02-plan → 03-implement (fresh subagent/slice) → 04-verify` without routine pauses; stop on ambiguities, rule conflicts, or failures (`icm/_rules/01-change-pipeline.md` §6). Ask the owner to test only after the push to `main`, with the list of new features (`icm/_rules/01-change-pipeline.md` §7).

## Where things live

| Folder | Holds |
|---|---|
| `icm/` | Central ICM context layer (`icm/CONTEXT.md`) |
| `icm/specs/` | Single active run: 01-spec → 02-plan → 03-implement → 04-verify |
| `icm/_rules/` | Canonical invariants; stack facts only in `icm/_rules/11-stack-adapters.md` |
| `icm/_templates/` | Artifact starters for specs, plans, verify, checks, and contexts |
| `icm/_tools/` | `links.py`, `check_caps.py`, `check_icm.py`, and `check_ui.py` |
| `icm/docs/` | Documentation shelf, UI kit, roadmap (`roadmap-todos.md`), and `history.md` |
| `icm/_archive/` | Finished runs (tracked in git) and superseded material |
| `tailrtc/` | Pure-C11 WebRTC/ICE/DTLS/SRTP/SCTP engine |
| `shared/` | Shared C11 utilities (`TailOpus`, `MiniQr`, transfer pacer) |
| `linux/` | Native C11 Wayland host, headless CLI, power/session/unlock, Hub UI, `.deb` |
| `windows/` | Native Win32/Direct2D host and Linear/Obsidian Dark panel |
| `web/` | Zero-framework ESM browser viewer (Linear/Obsidian Dark) |
| `android/` | Kotlin/Compose companion app (`com.ghostdesk.android`) |
| `desktop/`, `relay/` | Electron/React app (`ghostdesk-desktop`); static Rust STUN/TURN, WS master & cache relay (`lightsout-relay`) |
| `scripts/` | Minifier, local `.deb` build wrapper, and release helpers |
| `site/`, `tests/` | GitHub Pages site (Tailwind + Font Awesome); JS, web smoke, Linux and Windows tests |

## Non-negotiables

- No source edit before an approved spec and master plan for multi-file, 3+ task, schema/API/auth/route, or release work. Small fixes are exempt (`icm/_rules/02-auto-plan.md` §5).
- Every change ends at passing checks and Context Sync (`icm/_rules/03-docs-and-context-sync.md`, `icm/_rules/04-testing-and-verification.md`).
- Telegram crash-alert bot is explicitly **skipped** by owner request.
- Keep `POST /api/session/unlock` strictly auth-gated, rate-limited, and zero-password-logging (`explicit_bzero`).
- Keep AGPL-3.0-only compliance; document every feature and its purpose in `icm/docs/features.md` (`icm/_rules/12-feature-catalog.md`).
- Sign every Android APK with the one permanent key kept locally and in the GitHub secret; never generate or swap it (`icm/_rules/05-security-and-secrets.md` §6). No secrets, `.env`, build output, `.deb` artifacts, or logs in git.
- **Version, site, release watch & host sync:** Raise the version once and release once per run (`icm/_rules/08-git-and-release.md` §2). Any user-visible change updates `site/` in the same change (`icm/_rules/03-docs-and-context-sync.md` §2). On every release, update `site/` from the new release data, watch GitHub Actions CI/Release/Pages until green (fix & re-push on failure), and update Lightsout locally (OTA + icon sync + restart).
- Honor size caps, layer boundaries, i18n, and accessibility (`icm/_rules/07-file-size-and-boundaries.md`, `icm/_rules/10-i18n-and-accessibility.md`).

## Route by task

| If | Read first | Then |
|---|---|---|
| Small fix | `icm/_rules/02-auto-plan.md` §5 | edit directly, run checks |
| New feature or larger bugfix | `icm/specs/01-spec/CONTEXT.md` | follow 01 → 02 → 03 → 04 |
| Plan / design a change | `icm/_rules/02-auto-plan.md` §6 | spec + fine-grained master plan; stop & remind to use execute model |
| Execute one slice | `icm/specs/03-implement/CONTEXT.md` | that slice's files only |
| Verify or finish | `icm/specs/04-verify/CONTEXT.md` | checks, Context Sync, archive |
| Any UI or styling work | `icm/_rules/15-ui-consistency.md` | components from `icm/docs/ui-kit.md`, tokens from `icm/_rules/13-design-language.md` |
| Commands, versions, ports | `icm/_rules/11-stack-adapters.md` | — |
| Any ambiguity | `icm/_rules/00-invariants.md` | then the owning `CONTEXT.md` |

Checks: `python3 -I icm/_tools/links.py`, `python3 -I icm/_tools/check_caps.py`, `python3 -I icm/_tools/check_icm.py --require-clean-specs`.
<!-- caveman-blocks:start -->
Blocks: read .blocks/INDEX.md before writing a script.
<!-- caveman-blocks:end -->
