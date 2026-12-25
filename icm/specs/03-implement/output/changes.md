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
