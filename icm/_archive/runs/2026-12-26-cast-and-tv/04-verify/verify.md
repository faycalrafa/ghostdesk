# Verification — GhostDesk 2.2.0: casting and Android TV

Run slug: `cast-and-tv` · Plan: `master-plan.md` (also covers the tests 2.1.0 deferred)

## Commands run

| Command | Result |
|---|---|
| `node --experimental-default-type=module --test tests/*.test.mjs` | pass, 149/149 |
| `python3 tests/web_smoke.py` | pass, 0 console, page or HTTP errors |
| TailRTC build and CTest | pass, 9/9 |
| Linux full build and CTest (without `test_mdns`) | pass, 62/62 |
| Isolated `test_mdns` | pass, 1/1 |
| Linux headless build and CTest | pass, 61/61 |
| `:app:testDebugUnitTest :app:assembleDebug :app:lintDebug :app:minifyReleaseWithR8` | pass, 255 tests, 1 skipped, 0 lint errors |
| `./scripts/build-local-deb.sh` | builds passed; its unfiltered CTest fails on tests that need the other kind of network (`test_mdns` on the real one, `test_wol` or `test_tailscale` in a namespace); each passed in its own run above. The two `build-deb.sh` steps were then run directly: both 2.2.0 packages built |
| `python3 -I icm/_tools/links.py` | pass |
| `python3 -I icm/_tools/check_caps.py` | pass, 0 violations |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | run after archiving |

## Context Sync

- `icm/docs/{nearby-services,features,history,roadmap-todos}.md` updated; source-root contexts and `site/` were
  synced in slice 16 and no fix changes what they say.
- Run archived and indexed.

## Post-run repo status and audit

- Repo status: only source, test and `icm/` files changed; build output and `dist/` are ignored.
- Performance: not measured.
- Code architecture: low, `build-local-deb.sh` runs all of CTest unfiltered, so it depends on the network it is run on.
- Security: medium (fixed), a friend could move a computer onto their network unasked; low (fixed), a cast link from
  a web page was not shown; four low findings accepted, listed in `changes.md`.

## Decisions made (auto-proceed)

- Friends are asked before a computer in use of its Wi-Fi joins their network; own devices are not.
- Test faults were fixed in the tests; no assertion was weakened.
- Nothing was installed, restarted, tagged or released.

## Verdict

pass — recorded in `check.md`. Nothing was tried on real devices; the checklist is in `changes.md`.
