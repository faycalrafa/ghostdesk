# Deployment and irreversible actions

Canonical source for releasing a verified build. Run only when deployment is explicitly approved.

## 1. Preconditions

- Repository clean and pushed; verification suite passed.
- The version bump is committed when runtime code changed.
- Required credentials and target access are available; never embed them in the repository.
- A rollback path exists and is named in the plan.

## 2. Environment

- Production mode, not development/debug mode; all auth bypasses and verbose fixtures disabled.
- High-entropy secrets; least-privilege credentials; secrets injected at runtime, never baked into
  the image or client bundle.
- Public surfaces expose only the intended ports/routes. Internal service, database, RPC, and
  admin ports stay on the private network.
- Data stores support the transactional/isolation guarantees the application assumes; document
  that requirement in `icm/_rules/11-stack-adapters.md`.

## 3. Sequence

0. One run makes one release. Slices, fixes found by `04-verify` and CI repairs before the tag
   never make another one; a failed release job is repaired under the same version while nothing
   was published, and with a PATCH version otherwise.
1. Re-run the full verification suite from `icm/_rules/11-stack-adapters.md`.
2. Update the landing site (`site/index.html`) to match the new release data (version fallback, What's New highlights, features, and asset links), verifying desktop & mobile layouts with zero horizontal overflow or visible native scrollbars.
3. Push to `main` with `VERSION` bumped and `site/index.html` ready (no `id="next"` banner): `.github/workflows/release.yml` automatically checks readiness, runs TailRTC + Linux + Desktop + Android builds/tests/lint, creates and pushes the immutable `v<ver>` tag, and publishes the GitHub Release as soon as every build finishes. (Manual `v*` tag pushes and `workflow_dispatch` remain supported.)
4. Deploy the exact tag; never deploy “latest” without noting the resolved digest/tag.
5. Verify health, version, and the changed route/shape live.
6. Update the local host machine installation (OTA via `ghostdesk update` + restart daemon, or `.deb` install) and verify `ghostdesk status` reports the new version. The OTA also brings the desktop app's code (it loads it at its next start); only a new Electron needs the new `ghostdesk-desktop` `.deb`.
7. Monitor GitHub Actions workflows (`CI`, `Release`, `Deploy GitHub Pages`) to completion after every push to `main` or `v*` tag (`gh run list` / `gh run watch`).
8. Record the result and rollback trigger in `icm/specs/04-verify/output/verify.md`.

## 4. Irreversible actions

Production deploy, publish, destructive migration, force-push, and release tagging are gated:
they require fresh explicit confirmation, even inside an approved plan. Docs-only changes do not
need a deployment.

## 5. Build & Release Monitoring / Failure

- After pushing to `main` or any `v*` tag, always watch the resulting GitHub Actions runs (`gh run list --repo faycalrafa/ghostdesk -L 5`, `gh run watch <id> --exit-status`) until every job finishes. Because `release.yml` also triggers on `main` (skipping in `check-release` when the tag already exists or `site/index.html` still has `id="next"`), verify the automatic tag and GitHub Release appear whenever `VERSION` is bumped.
- If any CI or Release job fails (Linux `.deb`, Windows `x64`, Android `.apk`, GitHub Pages, or `publish-release`): inspect the failed job logs (`gh run view <id> --log-failed`), fix the root cause, re-verify locally, commit, push to `main` (and re-tag / bump patch version as needed), and watch the workflow again until all jobs are green.
- If a check or deploy target is genuinely unreachable (missing secret, auth scope, outage), stop and report the exact blocker. Do not mask exit codes, retry destructively, or leave the environment in a partially updated state.
