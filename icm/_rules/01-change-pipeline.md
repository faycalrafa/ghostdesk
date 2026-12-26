# Change pipeline, gates, and handoffs

Canonical source for how a change moves from request to done: the four gates, when to stop, and
how an approved master plan is executed. The stage map is [`icm/specs/CONTEXT.md`](../specs/CONTEXT.md);
each stage's exact inputs and steps are in its own `CONTEXT.md`.

## 1. The four gates

1. **Specification gate.** A person approves `icm/specs/01-spec/output/spec.md` (goal, observable
   requirements, edge cases, out-of-scope, acceptance). No plan or code before approval.
2. **Plan gate.** A person approves `icm/specs/02-plan/output/master-plan.md`, written to the slice
   standard in `icm/_rules/02-auto-plan.md`. No source edit before approval.
3. **Implementation gate.** Every slice is `[x]` in `master-plan.md`, its verification passed, and
   `icm/specs/03-implement/output/check.md` starts with `pass`. No unplanned file changed.
4. **Verification gate.** Every verification command in the plan passes, Context Sync is complete
   (including the run archive), and
   `icm/specs/04-verify/output/check.md` starts with `pass`.

## 2. Stop rules

- One stage, one job. Do not write the plan while writing the spec; do not implement while
  planning. Exception: when the user explicitly requests a plan (`"plan"`, `"start by planning"`,
  or similar), complete `01-spec` and `02-plan` in one planning pass, then stop at the plan gate
  and remind the user to switch to a cheaper execute model to save tokens during slice execution
  (`icm/_rules/02-auto-plan.md` §6).
- Stop at the earliest wrong turn. A failed check returns to the stage that can fix it.
- A slice that needs a file, symbol, or change its plan does not name stops with
  `fail: deviation — <what>`; the executor never improvises. The fix is a re-plan, unless the
  user agrees to it as a small fix (`icm/_rules/02-auto-plan.md` §5).
- Deployment and other irreversible actions are a separate, explicitly approved step; never a
  side effect of implementation or verification.
- If a requirement conflicts with a rule, stop and surface the conflict in the spec.
- Status is on disk: an artifact in `output/` plus a `check.md` verdict. Conversation is not status.

## 3. One active run

`icm/specs/*/output/` holds exactly one run at a time. A new request starts only when every output
folder is empty (`.gitkeep` only) or the previous run has been archived by `04-verify` to
`icm/_archive/runs/` — tracked and committed, never git-ignored (`icm/_rules/03` §3).

## 4. Executing an approved master plan

Never execute several slices inside one continuous context. Use the first mode the tool supports:

### Mode 1 — isolated subagent per slice (default: Claude Code, Antigravity, OpenCode)

- The main session is a **thin orchestrator**. It reads only `master-plan.md`'s slice checklist
  and the verdicts subagents return. It never reads source files and never edits code, except for
  an agreed small fix (`icm/_rules/02-auto-plan.md` §5).
- For the first unchecked slice (`- [ ]`), spawn a **fresh, non-fork subagent**: clean context, no
  inherited chat history, the fastest/cheapest capable model available. One slice at a time,
  sequentially; never two slices in parallel.
- The subagent reads only `AGENTS.md`, `icm/specs/03-implement/CONTEXT.md`, its slice in
  `master-plan.md`, and the files that slice lists. It follows `icm/specs/03-implement/CONTEXT.md`
  and returns only the 3–5 line verdict defined there, then terminates.
- On `pass`, spawn a fresh subagent for the next unchecked slice. On `fail`, stop immediately and
  report the exact blocker to the human (§5). Never retry a failed slice with a new subagent
  unless the human says so.
- When every slice is `[x]`, run `04-verify` in one more fresh subagent, then report its verdict.

Subagent brief (copy verbatim, filling `N`):

```text
Execute Slice N of icm/specs/02-plan/output/master-plan.md. Read only AGENTS.md,
icm/specs/03-implement/CONTEXT.md, Slice N, and the files Slice N lists. Follow
icm/specs/03-implement/CONTEXT.md exactly. Reply with only the 3–5 line verdict it defines.
```

### Mode 2 — native session handoff

If the tool cannot spawn subagents but can hand off to a clean session: complete one slice, write
its state to `master-plan.md` and `icm/specs/03-implement/output/check.md`, then trigger the
handoff with the instruction `continue`.

### Mode 3 — manual `/clear` fallback

Only if the tool can neither spawn isolated subagents nor hand off: complete one slice, update
`master-plan.md` and `check.md`, stop, and tell the human exactly:

> Stage/Slice complete. Run `/clear` (or open a fresh session) and type `continue` to proceed.

## 5. Human escalation

Escalate directly to the human in the active session (never via a development-time Telegram
reporting script) when blocked by:

- a missing credential, secret, or external access,
- an ambiguous requirement or architectural conflict,
- a failed check, slice deviation (`fail: deviation`), or blocking runtime error, or
- an irreversible or gated action (deploy, publish, destructive migration, force-push).

State the exact blocker, command or error excerpt, what was already tried, and concrete options
with a recommendation, then stop and wait for the human's decision. Never advance a gate on an
unanswered question or a failed check, and never print a secret in the escalation.

## 6. Auto-proceed mode (`auto-proceed`)

Trigger when the user invokes `auto-proceed` or equivalent wording ("proceed without my
approval", "don't wait for approval", "run end to end without stopping").

- **Never skip the pipeline**, except for small fixes (`icm/_rules/02-auto-plan.md` §5).
  `auto-proceed` removes routine approval pauses — it does **not** skip `01-spec`, `02-plan`
  (`icm/specs/02-plan/output/master-plan.md`), `03-implement`, or `04-verify`, and it does **not**
  collapse slices into one context.
- **Never substitute built-in plan mode.** A tool's internal plan/execute handoff (such as
  `exit_plan_mode`) is not a replacement for `icm/specs/` artifacts or §4 isolated slice subagents.
- **Autonomous flow:**
  1. `01-spec`: write `icm/specs/01-spec/input/request.md` and `icm/specs/01-spec/output/spec.md`;
     record `Status: auto-approved YYYY-MM-DD (auto-proceed)` and advance to `02-plan`.
  2. `02-plan`: write `icm/specs/02-plan/output/master-plan.md` meeting
     `icm/_rules/02-auto-plan.md` §3; record `Status: auto-approved YYYY-MM-DD (auto-proceed)` and
     start §4 slice execution.
  3. `03-implement`: execute every slice sequentially via §4 (one fresh, non-fork subagent per
     slice), updating `master-plan.md`, `changes.md`, and `check.md` after each slice.
  4. `04-verify`: run in a fresh subagent — execute all verification commands (`icm/_rules/11`),
     `links.py`, `check_caps.py`, `check_icm.py --require-clean-specs`, Context Sync
     (`icm/_rules/03`), and archive the run.
  5. **Git finish per workdir:** finish each affected repository whose verification passed in the
     order of §7. Never push a repository whose checks failed.
- **Mandatory stop conditions (even under `auto-proceed`):**
  - **Meaningful ambiguity:** any open question whose answer would materially change user-facing
    behaviour, architecture, schema/API contract, security/permissions, or scope. Ask the concrete
    question(s) with your recommended option and **stop for user input**.
  - **Hard blockers:** rule conflicts, failed verification checks, slice deviations
    (`fail: deviation`), or missing credentials/secrets (§2, §5).
  - **Unrequested irreversible external actions:** production deploy, destructive migration,
    force-push, or OTA/package publish remain gated (`icm/_rules/09`) unless explicitly requested in
    the prompt.
- **Clear requests & decision reporting:** when the request is clear and only routine choices
  remain, take the recommended route without stopping, record each decision in `verify.md`
  (`## Decisions made`), and report every decision made in the final response.

## 7. End of a run

Order: full checks, archive, commit, push to `main`, CI green, one release, local host update.
Commit and push follow `icm/_rules/08-git-and-release.md`; the release and host update follow
`icm/_rules/09-deployment.md`, including its confirmation gate.

Only then, and never before, list each new feature in one line with how to reach it, and ask once
whether the owner wants to test them.

## Applies to

Every change. The auto-plan threshold and slice standard are in `icm/_rules/02-auto-plan.md`.
