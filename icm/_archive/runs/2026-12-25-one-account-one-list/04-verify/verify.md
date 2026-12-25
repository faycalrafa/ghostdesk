# Verification — one account, one device list

Run slug: `one-account-one-list` · Plan: `icm/specs/02-plan/output/master-plan.md`

## Commands run

All rerun after the review fixes, on 2026-12-25.

| Command | Result |
|---|---|
| L: full build and `ctest` without `test_mdns` | pass, 40 of 40 |
| L: headless build and `.blocks/nearby-e2e.py` | pass, `"ok": true` |
| `.blocks/nearby-e2e.py --android` (needs `JAVA_HOME`) | pass, `"ok": true` |
| A: `testDebugUnitTest`, `assembleDebug`, and `compileDebugAndroidTestKotlin` | pass, `BUILD SUCCESSFUL` |
| `node --test tests/*.test.mjs` | pass, 101 of 101 |
| `test_nearby_auto`, `test_nearby_access` under ASan/UBSan and TSan | pass |
| Both new engine tests with their fix taken out | fail, as they should |
| `python3 -I icm/_tools/links.py` | pass |
| `python3 -I icm/_tools/check_caps.py` | pass, 0 violations |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | pass after archiving |

## Context Sync

- [x] `linux/CONTEXT.md`, `android/CONTEXT.md` updated (slice 5)
- [x] `AGENTS.md`: no module or route changed
- [x] `icm/_rules/11-stack-adapters.md` updated (slice 5)
- [x] `icm/docs/` and `history.md` updated; `site/index.html` in `#next`
- [x] Run archived to `icm/_archive/runs/2026-12-25-one-account-one-list/` and indexed

## Post-run repo status and audit

- **Repo status:** all changes uncommitted on `main`; new files are sources, tests, two `.blocks` scripts and this run; no secret or build output among them.
- **Performance:** no issues found. Account setup takes a moment on purpose (PBKDF2, 600000 rounds).
- **Code architecture:** no issues found; layer and size checks pass.
- **Security:** reviewed access from outside, grants, attempt limits, prompts, wiping, automatic pairing and parsers.

| Severity | Finding | State |
|---|---|---|
| High | A device knowing the old passkey could stall a pairing until the passkey was changed, and then be stored as paired (remote control). Linux only; Android already checked. | Fixed, tested |
| Medium | A stranger using the owner's username stood under `My devices` unmarked until pairing with it failed; the spec requires the mark. | Fixed, tested |
| Low | A device removed in the instant its permission was made could keep it. | Fixed, tested |
| Low | A stranger's session that is already running goes on past the 12 h limit of the permission; disconnecting ends it. | Open |
| Low | Another person's computer cannot read the phone's clipboard, but its page can still write to it. | Open |
| Low | The parsed account file, with the secret, is freed without being wiped. | Open |
| Note | No lock-screen check of its own: a request on a locked computer is refused when nobody answers in 60 s. | As 1.9 |
| Note | Tailscale: the whole tailnet can still open the computer without asking. | Known limit in the spec |

No access without a permission, token or owner's answer was found; grants are bound to device and address,
compared in constant time, kept in memory only, and the QR token is refused on a port opened for them.

## Not verified

- Nothing was tried on a real phone (owner's decision). For the owner to try on the Pixel 5 and this computer: set both
  up, see them pair, connect without QR, one row on each, a file each way, remove and pair again; then another username
  on the phone: send with Accept, `Ask to connect` refused and allowed.
- Emulator screen tests and panel pictures were not rerun after the mark for strangers was added.
- A locked screen on a real desktop.
- `test_mdns` was excluded from the runs, as the plan says.

## Decisions made (auto-proceed)

- The three findings above were fixed inside the approved spec and contract.
- The mark for a stranger is a line or heading; grouping by username is unchanged.

## Verdict

pass — recorded in `check.md`.
