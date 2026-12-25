# Verification — nearby sharing over Tailscale, 1.8.0

Run slug: `nearby-sharing-tailscale` · Plan: `icm/specs/02-plan/output/master-plan.md`

## Commands run (main session, after slice 7)

| Command | Result |
|---|---|
| Linux full build, CTest | pass: 33 of 33 |
| Linux headless build, `nearby-e2e.py` | `"ok": true` |
| `nearby-e2e.py --android` (slice 7) | `"ok": true` |
| ASan/UBSan and TSan on the nine nearby and Tailscale tests (slice 7) | no report |
| Android unit tests, `assembleDebug`, `assembleRelease` | BUILD SUCCESSFUL |
| `connectedDebugAndroidTest` on the Pixel 5, before slice 7 | 45 tests, 0 failed, 1 skipped (run by hand instead) |
| Node tests; site test in release mode | 101 passed, 0 failed; pass |
| `links.py`, `check_caps.py`, `check_icm.py --require-clean-specs` | pass |

## By hand, Pixel 5 (debug app) and this computer (separate test host), 2026-12-25

- They found each other within 3 seconds; the menu file listed every device with its code and was removed when the host stopped.
- With every Wi-Fi connection of the test host blocked by a small preloaded library, the request fell back to Tailscale and said so,
  with the right code. Refused: nothing saved, the sender was told. Accepted: 5 MB arrived with the same SHA-256.
- Phone to computer through the app's file picker, same block: 5 MB, same SHA-256.
- The label was read on the phone in dark and light mode, with a stand-in device.

## Security review

Independent review before slice 7: no blocking finding, three to fix, seven minor. All ten were fixed with a test each that fails
without the fix. The fixes themselves were checked by their tests and by the hand test, not by a second review.

## Open

- A relay on the same Tailscale network can still be listed when it answers first or while the real address misses a hello. It can delay or
  block, never read or redirect files.
- A phone whose app was closed can stay in the menu for some minutes over Tailscale; sending then reports that it cannot be reached.

## Never tried

- The phone on mobile data, GNOME Files and Nemo, several files chosen at once in Dolphin, a second person's device, a drop from Dolphin,
  receiving with the app closed, Android versions other than 14.

## Audit

- **Repo:** on `main`; every untracked path belongs to the run; no secrets, packages or build output.
- **Performance:** one search thread; phones are asked every 10 s only while someone looks, else every 5 minutes.
- **Architecture:** menu and Tailscale search are modules of their own; no cap violations.
- **Security:** see above. `/api/nearby` stays local-only.

## Decisions made

- The Wi-Fi route was blocked in the test host instead of switching off the phone's Wi-Fi, which was the owner's to change.

## Verdict

pass
