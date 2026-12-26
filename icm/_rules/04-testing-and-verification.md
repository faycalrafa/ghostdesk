# Testing and verification

Canonical source for automated coverage, verification commands, the no-browser default, and what
counts as evidence.

## 1. No browser automation by default

Never use a browser automation tool or browser-inspection agent to test pages unless the user
explicitly asks for it. Verify with unit and integration tests, type checks, builds, boundary
scripts, and HTTP/TCP checks (`curl`, health endpoints).

## 2. Test what can hurt

Tests are required for authentication, permissions, pairing, wire formats, parsers of foreign
input, storage and file paths. They are optional for screens, wording, styling and combinations of
options. One happy path and the dangerous failures are enough. Never delete a passing test unless
its feature is removed.

## 3. Commands

The exact test, lint, type-check, boundary, and build commands are defined once in
`icm/_rules/11-stack-adapters.md`. Run them from the repository root or the documented directory.
A command in a plan is the step; do not substitute a weaker check.

Three stack-agnostic workspace checks always run, from the repository root:

```bash
python3 -I icm/_tools/links.py
python3 -I icm/_tools/check_caps.py
python3 -I icm/_tools/check_icm.py --require-clean-specs
```

`check_caps.py` enforces the size caps in `icm/_rules/07-file-size-and-boundaries.md` §1;
`check_icm.py` enforces the `icm/` layout, root pointers, and run archive contract. Both exit `1`
on any violation.

**Two levels:** a slice runs its build and only the tests of the code it changed; the full suites
of `icm/_rules/11-stack-adapters.md` run once per run, in `04-verify`. `.blocks/web-shots.py`,
`.blocks/live-fps.py`, `.blocks/nearby-e2e.py`, `.blocks/android-shots.py`, `tests/web_smoke.py`
and emulators run only when the owner asks for them.

**Exception, screens:** a change people can see is checked on pictures of the changed screens and
their sibling, only those, with `icm/_tools/check_ui.py` (`icm/_rules/15-ui-consistency.md` §7).

## 4. Live verification

When a route, port, or startup path changes, confirm the live process: health endpoint, changed
route, and expected status/payload. Never mark a feature done if a suite, coverage gate, or live
check fails.

## 5. Zero hand-waving

These are defects, not style preferences:

- Claiming a task is done without running the named check and showing its evidence.
- Placeholder implementations, empty catch blocks, `TODO`/`FIXME` without an owner and a next
  action, or functions that only pretend to work.
- Silent fallbacks that turn a failure into a fake success.
- Editing files outside the approved plan, or broadening scope without re-planning.
- Guessing a credential, path, or API shape instead of asking (`icm/_rules/01` §5).

## 6. Post-massive-run repo status and audit report

After any massive run (multi-slice run, major feature, cross-module change, or large refactor),
always run a repository status check and deliver a written audit report to the user before marking
the work complete:

1. **Repository status:** run `git status -sb` and `git diff --stat` (plus branch/sync status).
   Confirm there are no stray or untracked build artifacts, accidental edits, leftover debug code,
   or unarchived files in `icm/specs/`.
2. **Audit report to the user**, once per run: one list of findings with severity and file path,
   at most 15 lines, covering performance, code architecture and security (or state
   `no issues found`).

Record the summary in `icm/specs/04-verify/output/verify.md` and present it directly to the user
in the final response.

## 7. Completion gate

- Tests, linters, type checks, boundary checks, and build pass, with the tests §2 requires.
- `python3 -I icm/_tools/links.py`, `python3 -I icm/_tools/check_caps.py`, and
  `python3 -I icm/_tools/check_icm.py --require-clean-specs` exit `0`.
- For massive runs, repository status is checked and the performance, code architecture, and
  security audit report is recorded in `verify.md` and delivered to the user.
- Context Sync and the run archive are complete (`icm/_rules/03-docs-and-context-sync.md` §3).
- `icm/specs/04-verify/output/verify.md` and `check.md` were written; `check.md` starts with `pass`.
