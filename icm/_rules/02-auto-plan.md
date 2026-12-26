# Auto-plan threshold and slice standard

Canonical source for when a request must be planned before any source edit, and for what a
master plan and each of its slices must contain.

## 1. Trigger

Trigger auto-planning when **any** of these is true:

- The user explicitly asks to plan (e.g. `"plan"`, `"start by planning"`, `"plan first"`,
  `"make a plan"`, `"let's plan"`, or similar wording) — see §6.
- The request touches more than one module, service, package, or repository.
- It contains **3+ distinct tasks**.
- It changes a schema, API contract, wire protocol, auth model, route contract, or public type.
- It includes a release or deployment step: version bump, publish, push, destructive migration,
  or deploy command.
- It is expected to touch more than about five files or span more than one execution session.

If triggered: **do not edit source code.** Write the master plan and stop for approval.

## 2. Required action

1. Read `AGENTS.md` and only the relevant source-root `CONTEXT.md` files. Do not scan the whole
   tree or load unrelated rules.
2. Write `icm/specs/02-plan/output/master-plan.md` from `icm/_templates/plan.md`, meeting §3 for
   every slice, plus a **final gated step** for irreversible actions (version bump, publish, push,
   destructive migration, deploy) that always requires fresh explicit confirmation.
3. Stop, present the slice checklist for approval, and remind the user that the plan is done and
   they can switch to a cheaper execute model to save tokens during slice execution. Do not offer
   to "run all slices" in one session; execution follows `icm/_rules/01-change-pipeline.md` §4.
4. At the final gated step, ask again before any irreversible action.

## 3. Slice standard — executable by a smaller model

The planner does the thinking; the executor only types. A slice is ready when a smaller, less
capable model can execute it without guessing and without opening any file the slice does not
list. Every slice MUST state:

1. **Exact files and symbols.** Every file to create, edit, or delete by repository-relative path,
   and the exact functions, types, constants, routes, CSS selectors, or Markdown sections touched.
2. **Explicit edit instructions.** Numbered steps with the concrete logic, data shapes (field names
   and types), edge cases, and error handling, including the exact error value or message where
   one is returned. New public names are spelled out.
3. **Out of scope / do not touch.** The neighbouring files, symbols, and behaviours this slice must
   not modify, so the executor knows where to stop.
4. **Verification command and pass condition.** Copy-pasteable commands run from the repository
   root, and the exact expected result (exit code, test count, output line, or file content). A
   slice runs its build and only the tests of the code it changed
   (`icm/_rules/04-testing-and-verification.md` §3).
5. **Line cap and boundaries.** For each touched source file: expected size after the change, any
   split needed to stay at or under 500 lines (with the new file names), and the layer boundaries
   that apply (what the file may and may not import).
6. **Context Sync targets and rollback.** The `CONTEXT.md`/docs files this slice changes, and how
   to undo it.
7. **UI block, when anything visible changes.** The lines `Sibling`, `Recipe`, and `Components` of
   `icm/_rules/15-ui-consistency.md` §1, the exact kit component and token for each part of the
   screen, the text of every new string, and the states of its §4 that can occur. `icm/docs/ui-kit.md`
   and the sibling's file are in the slice's file list, marked read-only.

Forbidden in a slice — each is a plan defect that fails the plan gate:

- Vague verbs without a concrete target: "handle errors appropriately", "wire it up", "update
  accordingly", "clean up", "refactor as needed", "make it work", "etc.", "and so on".
- Pointers instead of content: "similar to X", "follow the existing pattern", "see the spec".
- Design left to the executor: "a nice layout", "modern look", "style it well", "suitable icon".
- Unbounded scope: "and any related files", "where needed", "if necessary" without the condition.
- `TBD`, `TODO`, or an open question. Resolve it in planning or ask through `icm/_rules/01` §5.

Size: one slice is one coherent change that one fresh context can finish and verify, in one
repository. **Group related work, but do not make a slice massive.**

- One slice covers the same change on several screens or themes, and a change together with its
  callers, tests, and locale strings.
- The version is raised once per run, in the first slice that changes runtime code
  (`icm/_rules/08-git-and-release.md` §2); docs join the last slice of their repository. A one-line edit never gets a
  slice of its own. The last slice always includes `python3 -I icm/_tools/links.py`,
  `python3 -I icm/_tools/check_caps.py`, and `python3 -I icm/_tools/check_icm.py` in its
  verification, run from the repository root.
- Keep a slice to about 10 files (a set of locale files counts as one) and about 6 numbered
  instructions. Split it when it would be larger, or would mix backend and frontend work.

Order slices so each one leaves the tree passing.

## 4. Cross-repository requests

If the request touches more than one repository, write a master plan in each affected repository
(or one primary plan with explicit per-repository slices). Every slice names its repository and
verification command. Both must pass before the gated push or deploy. Never push or deploy one
repository as an implicit side effect of finishing the other.

## 5. Small fixes and other exceptions

A **small fix** corrects existing behaviour, stays in one module, edits at most 3 source files
(tests, locale strings, docs, and the version bump not counted), and changes no schema, API or
route contract, auth, payment, or security behaviour. Anything else follows §1.

A small fix takes **no spec, master plan, slices, subagents, or run archive**, even where §1 would
otherwise trigger. The main session edits it directly, adds or updates a test where `icm/_rules/04-testing-and-verification.md` §2 requires one, runs the checks for
each side it touched (`icm/_rules/11-stack-adapters.md`), and updates any doc the change makes wrong.

A small fix for a failed slice or `04-verify` check works the same way once the user agrees to it:
the main session fixes it, reruns the failed check and the full suite, and records it in the run's
`changes.md`, `verify.md`, and `check.md`. No new slice, and requirements that already passed are
not reviewed again. The run is then archived as usual.

Planning is also skipped for a typo, copy change, or read-only audit, and when the request says
"skip plan" or "execute directly". Plan and archive gates elsewhere in `icm/_rules/` apply to planned
runs only. Commit, push, and deploy keep their usual approval, and every change still ends at a
check.

`auto-proceed` (or "proceed without my approval") is **not** a "skip plan" exception: apart from
small fixes, it still runs the full `01-spec` → `02-plan` (`master-plan.md`) → `03-implement` (fresh subagent per slice) →
`04-verify` → commit/push pipeline without routine approval pauses (`icm/_rules/01-change-pipeline.md`
§6). A tool's built-in plan/execute mode (`exit_plan_mode`) never replaces `master-plan.md` or
`icm/_rules/01-change-pipeline.md` §4.

An explicit plan request (`"plan"`, `"start by planning"`, or similar) is never skipped by the
small-fix rule — always follow §6.

## 6. Plan-first mode (explicit plan request)

Trigger whenever the user asks to plan using phrasing such as `"plan"`, `"start by planning"`,
`"plan first"`, `"make a plan"`, `"let's plan"`, or anything similar.

1. **No source edits and no slice execution.** Never edit application source code or enter
   `03-implement` during a plan-first request, even if the task would otherwise qualify as a
   small fix (§5).
2. **Write precise specs first (`01-spec`).** Save the user prompt to
   `icm/specs/01-spec/input/request.md` and write a complete, testable
   `icm/specs/01-spec/output/spec.md` (goal, observable requirements, non-goals, edge cases,
   affected layers, acceptance) with `Status: draft`. If a meaningful ambiguity or rule conflict
   blocks planning, stop and ask before continuing (`icm/_rules/01-change-pipeline.md` §5).
3. **Explore source and write a granular, fine-grained master plan (`02-plan`).** Advance
   directly to `icm/specs/02-plan/output/master-plan.md` (from `icm/_templates/plan.md`,
   `Status: draft`). Read every source file the change will touch, split the user prompt into
   proper, coherent, self-contained slices ordered so each leaves the tree passing, and make
   every slice strictly conform to §3 (exact files and symbols, fine-grained numbered edit
   instructions with concrete logic/data shapes/edge cases, explicit do-not-touch bounds,
   copy-pasteable verification commands and pass conditions, line caps/boundaries, Context Sync
   targets, and rollback — zero vague verbs, zero pointers-instead-of-content, zero TBDs).
4. **Stop and remind the user to switch to an execute model.** Stop immediately after writing
   `spec.md` and `master-plan.md`. Present the slice checklist and artifact paths for review,
   and explicitly remind the user that the plan is done and they can switch to a cheaper,
   faster **execute model** to save tokens during slice execution (then approve or reply
   `continue` to mark `spec.md` and `master-plan.md` approved and run slices via
   `icm/_rules/01-change-pipeline.md` §4).

## Applies to

Every module. Routed from `AGENTS.md` and referenced by `icm/specs/02-plan/CONTEXT.md`.
