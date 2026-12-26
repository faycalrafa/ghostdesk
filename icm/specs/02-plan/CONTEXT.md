# 02-plan — design the change

One job: produce a master plan of slices that a smaller model can execute without guessing.

## Inputs

- Working (this run): `../01-spec/output/spec.md` (approved)
- Reference (every run): `../../../AGENTS.md`
- Reference (every run): source-root `CONTEXT.md` files the spec touches
- Reference (every run): `../../_rules/02-auto-plan.md`
- Reference (every run): `../../_rules/07-file-size-and-boundaries.md`
- Reference (every run): `../../_rules/11-stack-adapters.md`
- Reference (every run): `../../_templates/plan.md`
- Bug-fix or regression only: `../../_archive/runs/INDEX.md`, then that one past run's
  `icm/_archive/runs/{run}/03-implement/changes.md` and
  `icm/_archive/runs/{run}/04-verify/verify.md` (`icm/_rules/00-invariants.md`, Archive access)

Do NOT load: all module contexts, all rules, the rest of `icm/_archive/`, or other runs' plans.

## Process

1. If the spec is missing, stop. If the spec is unapproved, stop unless running under an explicit plan request (`icm/_rules/02-auto-plan.md` §6).
2. Read every source file the change will touch, so the plan can name exact symbols. This is the
   only stage that explores source; the executor will not.
3. Write `output/master-plan.md` from `icm/_templates/plan.md`: run slug, goal, inputs read, the
   slice checklist, one granular, fine-grained section per slice meeting `icm/_rules/02-auto-plan.md`
   §3, the final gated step, and risks. Split the user prompt into proper, self-contained slices;
   a change below the auto-plan threshold is still one slice.
4. Take verification commands verbatim from `icm/_rules/11-stack-adapters.md`; always include
   `python3 -I icm/_tools/links.py`, `python3 -I icm/_tools/check_caps.py`, and
   `python3 -I icm/_tools/check_icm.py` in the last slice.
5. Confirm authorization/scope, data/schema impact, i18n/accessibility, and file-size splits.
6. Self-check every slice against the forbidden list in `icm/_rules/02-auto-plan.md` §3; rewrite
   any vague line before presenting.

## Outputs

- `output/master-plan.md` — every slice unchecked (`- [ ]`), status `draft` until approved

## Check

The user approves `master-plan.md`; set its status line to `approved YYYY-MM-DD`. When stopping for approval (especially after an explicit plan request, `icm/_rules/02-auto-plan.md` §6), present the slice checklist and remind the user that the plan is done and they can switch to a cheaper execute model to save tokens during slice execution. Under
`auto-proceed` (`icm/_rules/01-change-pipeline.md` §6), record
`Status: auto-approved YYYY-MM-DD (auto-proceed)` and start `icm/_rules/01-change-pipeline.md` §4
slice execution immediately unless a meaningful ambiguity or rule conflict requires user input.
Execution then follows `icm/_rules/01-change-pipeline.md` §4. No source file is edited in this
stage.
