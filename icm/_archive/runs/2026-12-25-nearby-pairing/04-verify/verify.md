# Verification — pairing for nearby sharing (v1.9.0)

Run slug: `nearby-pairing` · Plan: `icm/specs/02-plan/output/master-plan.md`

## Commands run

| Command | Result |
|---|---|
| `cmake --build linux/build-full` + `ctest --test-dir linux/build-full -j4 -E '^test_mdns$'` | pass — `100% tests passed, 0 tests failed out of 36` (run again after the wipe fixes) |
| `cmake --build linux/build-headless` | pass — no warnings |
| ASan/UBSan build, `ctest -R 'json\|nearby\|http\|local_auth\|routes'` (`ASAN_OPTIONS=verify_asan_link_order=0`) | pass — `100% tests passed, 0 tests failed out of 14` |
| `python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli` | pass — `"ok": true`, pairing: number, passkey, direct, removal, who, anonymous announcement |
| `python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli --android` | pass — `"ok": true`, number/passkey/direct both ways, removal, paired devices only |
| `./gradlew :app:testDebugUnitTest :app:assembleDebug :app:assembleRelease` | pass — `BUILD SUCCESSFUL`, 0 failures; new `NearbyOwnerTest.aChangeWhileStoringStillCounts` fails with the fix turned off |
| `./gradlew :app:connectedDebugAndroidTest` | not run — the Pixel 5 dropped off wireless debugging; the owner chose to release without it |
| `GHOSTDESK_RELEASE_VERSION=1.9.0 node --test tests/*.test.mjs` | pass — `# pass 101`, `# fail 0` |
| Site at 360 and 1280 px (headless Chrome) | pass — no horizontal overflow seen |
| `python3 -I icm/_tools/links.py` | pass — `0 broken` |
| `python3 -I icm/_tools/check_caps.py` | pass — `0 violations` |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | pass after archiving (see below) |

## Context Sync

- [x] `linux/CONTEXT.md` (wiping of request bodies), `android/CONTEXT.md`, `tests/CONTEXT.md` updated in the run
- [x] `AGENTS.md` routing unchanged (no new module or route group)
- [x] `icm/_rules/` unchanged (no invariant changed)
- [x] `icm/docs/features.md` (accepted risks), `icm/docs/history.md` updated
- [x] Run archived to `icm/_archive/runs/2026-12-25-nearby-pairing/` and indexed

## Post-run repo status and audit

- **Repo status:** `main...origin/main`, 83 tracked files changed (+2852 / −853), 54 new source, test and run files; no secrets, `.env`, `.deb`, APK, keystore or logs tracked.
- **Performance:** PBKDF2 600000 rounds runs once per passkey attempt, off the UI thread on both platforms; the phone's time for it was not measured. Wiping request bodies costs one pass over at most 4 MB for each request, and nearly all bodies are small JSON.
- **Code architecture:** Pairing stays in `linux/src/nearby/` and `android/.../nearby/`; the panel and UI only call it. Size caps hold.
- **Security:** two independent reviews. The first review's findings were fixed in slice 8. The second review found nothing serious and confirmed every slice 8 fix. Fixed from it: Android rechecks who may reach the phone after storing (low); passkey copies are wiped from the HTTP and JSON buffers on Linux (low). Accepted and documented: non-constant-time `BigInteger.modPow` on Android, pausing of pairing by many addresses, NFC mismatch for passkeys set on Linux, one-sided pairing after a refusal at the last step.

## Decisions made

- The owner skipped the hand test between the Pixel 5 and this computer, and the on-phone device tests, and released on automated tests only.

## Verdict

pass — recorded in `check.md`.
