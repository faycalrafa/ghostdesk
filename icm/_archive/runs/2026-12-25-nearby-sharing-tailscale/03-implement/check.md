pass

- Slice 1: pass — L: CTest `100% tests passed` (30 tests), `nearby-e2e` `"ok": true`; the four nearby tests are clean
  under ASan/UBSan and TSan.
- Slice 2: pass — L: CTest `100% tests passed` (30 tests), `nearby-e2e` `"ok": true`; the five nearby tests are clean
  under ASan/UBSan and TSan.
- Slice 3: pass — A: `BUILD SUCCESSFUL`; `nearby-e2e --android`: `"ok": true`; `connectedDebugAndroidTest` on the unlocked Pixel 5:
  45 tests, 0 failed, 1 skipped (`answersOverTailscale`, started by hand instead, passed).
- Slice 4: pass — A with `:app:assembleRelease`: `BUILD SUCCESSFUL`; `nearby-e2e`: `"ok": true`; CTest `100% tests passed` (30)
  after the main session updated the old text in `linux/tests/test_panel_nearby.c`. Screenshots on the Pixel 5, dark and light, show the label with a stand-in device over Tailscale.
- Slice 6: pass — L: CTest `100% tests passed` (31), `nearby-e2e` `"ok": true`; `test_nearby_menu` and the four other nearby
  tests are clean under ASan/UBSan and TSan.
- After slice 6, main session: `ghostdesk send --notify`, used by the menu, reports a send that cannot start.
- Slice 5: pass — L: CTest `100% tests passed` (31), `nearby-e2e` `"ok": true`; A: `BUILD SUCCESSFUL`; JS tests, `links.py`,
  `check_caps.py` and `check_icm.py`: exit 0.
- Slice 7: pass — L: CTest `100% tests passed` (33), `nearby-e2e` `"ok": true`; A: `BUILD SUCCESSFUL`; `nearby-e2e --android`: `"ok": true`;
  the nine nearby and Tailscale tests are clean under ASan/UBSan and TSan, as is the reviewer's stress test.
