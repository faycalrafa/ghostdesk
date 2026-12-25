pass

- Slice 1 — pass: full build `100% tests passed` (35 of 35); headless build and `nearby-e2e` `"ok": true`; both new tests clean under ASan/UBSan and TSan; `pairing-vectors` `"ok": true`; `check_caps` 0 violations.
- Slice 2 — pass: full build `100% tests passed` (36 of 36, three runs in a row); headless build and `nearby-e2e` `"ok": true`; `test_nearby_pairing` clean under ASan/UBSan and TSan; `check_caps` 0 violations, `links` 0 broken.
- Slice 3 — pass: full build `100% tests passed` (36 of 36); headless build and `nearby-e2e` `"ok": true`, also with an ASan/UBSan host; five nearby tests clean under ASan/UBSan and TSan; `check_caps` 0 violations, `links` 0 broken. One case of instruction 4 is open, see `changes.md`.
- Slice 4 — pass: full build `100% tests passed` (36 of 36); headless build and `nearby-e2e` `"ok": true`; `test_panel_nearby` clean under ASan/UBSan; every
  sheet looked at in pictures at 380 and 460 px; `check_caps` 0 violations, `links` 0 broken. Not tried in a real window with a real keyboard.
- Slice 5 — pass: `:app:testDebugUnitTest :app:assembleDebug` `BUILD SUCCESSFUL`; `nearby-e2e --android` and `nearby-e2e` `"ok": true`; the pairing tests three more times in a
  row; device tests compile; `check_caps` 0 violations, `links` 0 broken. Not run on a phone.
- Slice 6 — pass, device tests not run: `:app:testDebugUnitTest :app:assembleDebug` and `:app:assembleRelease` `BUILD SUCCESSFUL`; `:app:assembleDebugAndroidTest` compiles;
  `check_caps` 0 violations, `links` 0 broken. Open for the main session: `connectedDebugAndroidTest`, screenshots, 200 % type, TalkBack, light and dark.
- Slice 7 — pass: full build `100% tests passed` (36 of 36, without `test_mdns`); headless build and `nearby-e2e` `"ok": true`; `:app:testDebugUnitTest :app:assembleDebug` `BUILD SUCCESSFUL`
  (unit tests up to date, not run again); JS tests 101 passed, `fail 0`; `links` 0 broken, `check_caps` 0 violations, `check_icm` 0 violations before this box was ticked;
  since then it reports only that the output of `04-verify` is missing, which is the next stage.
- Slice 8 — pass, device tests not run: full build `100% tests passed` (36 of 36); headless build, `nearby-e2e` and `nearby-e2e --android` `"ok": true`; `:app:testDebugUnitTest :app:assembleDebug`
  `BUILD SUCCESSFUL`, device tests compile; ten nearby tests clean under ASan/UBSan and TSan; with each fix turned off in a copy, 12 of 12 on Linux and 11 of 11 on Android fail;
  the new panel sheets looked at in pictures at 380 px; `check_caps` 0 violations, `links` 0 broken. The new dialog and notifications of the app were not seen on a phone.
