# Feature catalog

Canonical source for documenting every user-facing and system feature and its purpose in ICM
format. One home: do not restate this text in a module context or stage contract; link to it.
Canonical home: `icm/_rules/12-feature-catalog.md` (under 200 lines).

## 1. Mandatory feature catalog

- Every project maintains `icm/docs/features.md` (instantiated from
  `icm/_templates/feature-catalog.md`). If the catalog grows beyond 500 lines, split it into an
  `icm/docs/features/` pack with a `CONTEXT.md` index and one file per domain or area.
- Every shipped, beta, planned, or deprecated **user-facing and system feature** must have an entry
  in the catalog explaining **what it is and why it exists** (its purpose).
- No undocumented feature may ship.

## 2. Required fields per feature

Each feature entry includes:

- **Feature**: concise, user-recognizable name.
- **Area / Module**: owning source root(s) or platform(s).
- **Purpose**: why this feature exists and the problem it solves.
- **Entry points**: UI control, CLI command, HTTP/RPC route, hotkey, intent, or background service.
- **Owning files**: canonical source path(s) where the behavior lives.
- **Status**: one of `active`, `beta`, `planned`, or `deprecated`.

## 3. Immediate update requirement

- Whenever a feature is added, changed, renamed, or removed, update `icm/docs/features.md` (or the
  owning file in `icm/docs/features/`) in the **same change** as the code.
- `icm/specs/04-verify/CONTEXT.md` must not pass until the feature catalog matches the live
  implementation and every new or modified feature has a clear purpose recorded.
- Deprecated or removed features must be updated to `deprecated` or moved to `icm/_archive/` rather
  than left silently stale.

## Verification

- Review `icm/docs/features.md` against the diff during `04-verify` to confirm every added,
  changed, or removed feature is accurately reflected with all six required fields.
- Run `python3 -I icm/_tools/links.py`, `python3 -I icm/_tools/check_caps.py`, and
  `python3 -I icm/_tools/check_icm.py --require-clean-specs`.

## Applies to

Every module and every feature-bearing change. Routed from `AGENTS.md` and `icm/docs/CONTEXT.md`.
