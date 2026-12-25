## Slice 1 — Cut testing rules, one release

- Files: `icm/_rules/01-change-pipeline.md`, `02-auto-plan.md`, `04-testing-and-verification.md`, `08-git-and-release.md`, `09-deployment.md`, `icm/specs/04-verify/CONTEXT.md`, `AGENTS.md`, `tests/CONTEXT.md`
- Tests added: none (rules only).
- decided: `09` §4 is listed in the slice table but has no edit instruction; left unchanged, and `01` §7 points to its confirmation gate.
- decided: `08` §2 also says a small fix outside a run raises the version in the same change, so "once per run" does not leave small fixes unversioned.


## Slice 2 — Same rules in ICM template

- Repository `/home/faycal/Documents/icm-template` (not committed). Files: `icm/_rules/01-change-pipeline.md`, `02-auto-plan.md`, `04-testing-and-verification.md`, `08-git-and-release.md`, `09-deployment.md`, `icm/specs/04-verify/CONTEXT.md`, `AGENTS.md`
- Tests added: none (rules only).
- decided: `02` §5 ("adds or updates a test") also now points to `04` §2, as in GhostDesk, so it does not contradict the new testing rule.
- decided: `01` §7 says "update of the locally installed build when the project has one" instead of GhostDesk's local host update.

## Slice 3 — Mascot pack in ICM template

- Repository `/home/faycal/Documents/icm-template` (not committed). Created: `icm/_rules/14-mascot.md`, `icm/docs/mascot/{CONTEXT,moods,drawing}.md`, `.blocks/ghost-svg.py`, 17 `icm/docs/mascot/assets/ghost-<mood>.svg`. Edited: `.blocks/INDEX.md`, `AGENTS.md`, `icm/docs/CONTEXT.md`, `icm/docs/history.md`.
- Tests added: none; `ghost-svg --check` covers the assets and was seen to fail on a changed file. All 17 rendered in headless Chrome (still and moving frames) and looked at.
- decided: assets that draw outside 64x64 (sleep, boo, umbrella, poof, ring, halo, searching, talking) use a wider square `viewBox` so nothing is clipped; geometry stays in the 64 box.
- decided: PEEK_KEYBOARD has no own face in the source (it is a position), so the asset shows the ghost behind an edge line. HELD is drawn as HAPPY, as in the source.
- decided: loops for one-shot moods: POOF 1.7 s (0.44 s burst), POP 1.26 s, BOO 1.5 s, umbrella 7 s. TALKING's 0.18 s is each way. BOO lightning is left out of the drawing.
- decided: removed one blank line in the template `AGENTS.md` to stay under its 60-line cap with the new row.
- decided: the template `README.md` still says rules `00`–`13`; not in this slice's files, left unchanged.
