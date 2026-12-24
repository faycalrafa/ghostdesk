# Verification — nearby sharing, step 1

Run slug: `nearby-sharing-wifi` · Plan: `icm/specs/02-plan/output/master-plan.md`

## Blocking finding

**The panel does not show this computer's own device code.** The host sends it (`tr_host_nearby.c`, `handle_list`),
but `tr_panel_nearby_parse` (`linux/src/panel/tr_panel_nearby.c:61-73`) reads only `visible`, `devices` and `transfers`,
and `tr_panel_state_t` has no field for it. Someone who drops files on a phone sees the phone's code, never their own.
The phone then says "The code must match the one on the sending device" (`NearbySection.kt:206`), which has nothing to match.

- The spec's Safety section says the code is "shown on both screens" and is "the only proof" before pairing exists.
- `icm/docs/features.md` says the same: a code "that matches the one on the other person's screen".
- Android shows its own code for this reason (`changes.md`, slice 8). On Linux only `ghostdesk nearby` prints it.
- Expected: the own code in the panel's nearby section, with a test and a picture at 380 and 460 px. Not fixed here, as instructed.

## Commands run

| Command | Result |
|---|---|
| Linux full build, CTest | pass: 28 of 28 (see note 1) |
| Linux headless build, CTest | pass: 27 of 27; no GUI library linked |
| Isolated mDNS run, `GD_MDNS_NET=1` | pass: 2 of 2 |
| Nearby, browse and panel tests, ASan/UBSan | pass: 5 of 5, no report |
| The same, TSan | pass: 5 of 5, no report (see note 2) |
| `nearby-e2e.py` | `"ok": true` |
| `nearby-e2e.py --android` | `"ok": true` |
| Node tests | 101 passed, 0 failed |
| `web_smoke.py` | PASS |
| Android unit tests, run again without cache | 66 run, 0 failed, 1 skipped (the end-to-end test, run by the block above) |
| `assembleDebug`, `assembleRelease` | BUILD SUCCESSFUL; APK 1.7.0 (9) |
| Signing certificate | equals `android/signing-cert.sha256` |
| `live-fps.py`, still / moving | 720p-30: 30.0 / 30.2; 1080p-60: 60.0 / 60.0 |
| Both `.deb` files, built outside the repository | pass: `libssl3t64` in Depends, `quality-menus.js` included |
| `links.py`, `check_caps.py` | pass: 0 broken, 0 violations |
| `check_icm.py --require-clean-specs` | not passing until the run is archived |
| Site test in release mode | not run: the site is prepared only after a pass |

1. The first run failed in `test_portal_pipewire` (SIGPIPE), in both builds. That test and its sources are not part of this
   change. It writes 8 bytes to file descriptor 0, which was a broken pipe in that run. With `/dev/null` as input it passes.
2. Run directly, 3 of 5 stopped at start with "unexpected memory mapping", TSan's conflict with address randomisation.
   With `setarch -R` all five ran to the end.

## Extra probes (isolated network, throwaway hosts)

- Port 7445 taken: the host started in 0.13 s on another port. Key unreadable: the host ran on, the command said "not available".
- Stopping took 0.01 to 0.02 s with a waiting request on either side and during a 900 MB transfer; no partial file was left.
- `/api/status` answered during that transfer. A request larger than the free space was refused with `space`.
- Panel rendered with no devices, with sessions and computers only, with an older host, and with all row kinds: no overlap.
- All Linux tests built with unsigned `char`, as on arm64, passed except `test_mdns`, which needs isolation.

## Review

- **Blocking findings of the security reviews:** closed. The id comes from the key alone and only one key form is accepted
  (`tr_nearby_identity.c`, `NearbyIdentity.kt`). All prompts start with a fixed heading, then code and size, then the quoted name.
- **CI and packaging:** `libssl-dev` is installed in both workflows; the new tests need no network or `unshare`. Read, not run on GitHub.
- **Quality:** old saved values, legacy presets and Data Saver migrate. Old viewer pages still work: without `steady` the
  host behaves as before. The Windows host ignores the new fields and uses the numbers sent.
- **Sessions, controller, uploads, shared text:** no regression found by reading and by the existing tests.

## Minor notes

- `features.md` says "Anything in a name that looks like a device code is shown as `…`". Not so for groups joined by `.`, `_`, `:`, `/` or
  `·`: `3F2A·91BC·44D0·E857` stays, and `·` is the separator the prompts use. The real code still comes first. Hide these too, or name the limit.
- `features.md` leaves out three accepted limits: whoever is listed first under an id keeps the place (Linux), very slow links can
  still fail, and protection against covering apps was tried only with simulated touches.
- An ordinary name such as "Face Cafe" becomes "…".
- The panel lists nearby devices under "Connected Devices", and "No devices found" appears beside a connected session.
- `.blocks/nearby-e2e.py`: a script that uses its `Host` class and crashes leaves hosts running; the block itself cleans up.

## Context Sync

- [x] Source-root `CONTEXT.md` files, `icm/_rules/11-stack-adapters.md`, `icm/docs/` and `history.md` were updated in slices 8c and 9
- [x] `AGENTS.md` routing: no change needed
- [ ] `features.md`: the points above
- [ ] Site for 1.7.0, archive and index row: only after a pass

## Post-run repo status and audit

- **Repo status:** on `main`, nothing committed; every untracked path belongs to the run; no secrets, packages or build output.
  The two test certificates hold no private key.
- **Performance:** no issues found.
- **Code architecture:** no violations; the missing own code is a gap in both the panel and its test.
- **Security:** the blocking finding above; the name-cleaning note is low.

## Never tried

- A real phone and computer finding each other and sharing on one Wi-Fi.
- A drop from Dolphin.
- A real overlay app over the Android dialogs.
- The final app on the Pixel 5: it last ran an earlier build, before the security fixes. The device tests were not repeated in this stage.
- A second person's device, and Android versions other than 14.

## Decisions made (auto-proceed)

- A missing code display counts as a failure because the spec makes comparing codes the only proof of who is asking.

## Second round (main session, small fix under `icm/_rules/02-auto-plan.md` §5)

- **Blocking finding fixed:** the panel shows `This computer's code: XXXX-XXXX-XXXX-XXXX` under its Devices heading, with a test.
  Picture checked at 460 px; not at 380 px, where the line needs about 240 px.
- **Minor notes fixed:** codes joined by dots, `·` and similar signs are hidden too; "Face Cafe", dates and photo names stay;
  `features.md` names the accepted limits; the heading says "Devices".
- **Rerun after the fix:** Linux 28 of 28, headless build, Android unit tests and release build, nearby tests under
  ASan/UBSan 5 of 5, `nearby-e2e.py` with and without `--android`, Node 101 of 101, web smoke, release-mode site test. TSan was
  not repeated: the fix touches no threads. The emulator device tests were not repeated.

## Verdict

pass
