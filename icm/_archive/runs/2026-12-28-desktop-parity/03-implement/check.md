pass

- Slice 1 — pass: V-desktop (119 tests, types, build), version test (2/2), links.py (0 broken), check_caps.py (0 violations), build-desktop-deb.sh + desktop-deb.py (ok).
- Slice 2 — pass (after the owner-approved fix of two unlisted tests): V-linux 4/4; V-desktop (119 tests, types, build);
  V-android (tests, lintDebug, assembleDebug) ok; net-e2e four stories ok; check_caps.py 0 violations; links.py 0 broken.
- Slice 3 — pass: V-linux (test_reach, test_host_hub, 6/6 matched); V-desktop (121 tests, types, build); hub.test.mjs 6/6; desktop-shots audit clean; check_caps.py 0 violations; links.py 0 broken.
- Slice 4 — pass: V-android (testDebugUnitTest, lintDebug, assembleDebug) BUILD SUCCESSFUL; check_caps.py 0 violations.
- Slice 5 — pass: V-desktop (124 tests, types, build); V-android (testDebugUnitTest, lintDebug, assembleDebug) BUILD SUCCESSFUL; shots audit clean; check_caps.py 0 violations; links.py 0 broken.
- Slice 6 — pass: V-android (testDebugUnitTest, lintDebug, assembleDebug) ok; V-desktop (124 tests, types, build); check_caps.py 0 violations; links.py 0 broken. By-hand check on the Pixel 5 not done.
- Slice 7 — pass: V-linux (test_call 1/1); V-desktop (124 tests, types, build); V-android (testDebugUnitTest, lintDebug, assembleDebug) BUILD SUCCESSFUL; check_caps.py 0 violations; links.py 0 broken.
- Slice 8 — pass: V-linux (test_clip 1/1; test_call, test_screen, test_host_hub, test_node ok); V-desktop (127 tests, types, build); check_caps.py 0 violations; links.py 0 broken.
- Slice 9 — pass: V-android (testDebugUnitTest, lintDebug, assembleDebug) ok; nearby-e2e --android ok with step `clip`; check_caps.py 0 violations; links.py 0 broken.
- Slice 10 — pass: V-linux (test_invite, test_net, test_nearby_qr, test_nearby_mesh 4/4); hooks build, reach-e2e and net-e2e (five stories) ok; check_caps.py 0 violations; links.py 0 broken.
- Slice 11 — pass: V-desktop (130 tests, types, build); shots dist/shots/code audit clean; bundle +142 KB; check_caps.py 0 violations; links.py 0 broken.
- Slice 12 — pass: V-android (testDebugUnitTest, lintDebug, assembleDebug) ok, one unrelated timing failure of NearbyAutoTest in one run, passed on rerun; net-e2e --android ok; check_caps.py 0 violations; links.py 0 broken; QrPictureTest compiled, not run (no device).
- Slice 13 — pass: V-linux (test_face, test_host_hub, test_person 3/3); full ctest 83/85, test_mdns and test_screen failed once under -j4 and passed alone; check_caps.py 0 violations; links.py 0 broken.
- Slice 14 — pass: V-desktop (134 tests, types, build); test_face, test_host_hub 2/2; shots dist/shots/face; check_caps.py 0 violations; links.py 0 broken.
- Slice 15 — pass: V-android (testDebugUnitTest 432 run, 0 failures; lintDebug, assembleDebug) ok; nearby-e2e --android ok with step `face`; check_caps.py 0 violations; links.py 0 broken. Not run on a device.
- Slice 16 — pass for its own tests: control-link.test.mjs 11/11; site.test.mjs has 1 failure that was there before (version 3.2.0 vs site 3.1.2, Slice 18); check_caps.py 0 violations; links.py 0 broken.
- Slice 17 — pass: V-android (testDebugUnitTest 443 run, 0 failures; lintDebug, assembleDebug) ok, one timing failure of NearbyPairedTest (untouched) in one run, passed on rerun; check_caps.py 0 violations; links.py 0 broken. By hand with a browser and a phone: not done (no device).
- Slice 18 — pass: tailrtc ctest 9/9; linux ctest 84/84 without test_mdns; reach-e2e and net-e2e ok; node tests 174/174; web_smoke PASS; V-desktop (134 tests, types, build); Android testDebugUnitTest, lintDebug, minifyReleaseWithR8 ok; check_ui ok; links.py 0 broken; check_caps.py 0 violations; check_icm.py 0 violations.

## By-hand checks still open

None of these has run. Gathered from `changes.md` (slices 1 to 18) and the spec's acceptance.

1. Two real devices meet over the Internet (R6), and on mobile data; calls on mobile data. Try this before the release (plan, Risks).
2. Desktop app: a real update brings the app along (`boot.cjs`); `release.yml`'s reordered desktop step has not run on CI.
3. Desktop window: light theme where it exists, keyboard walk, longest locale string (slices 1, 3, 5); screenshot of the clipboard row and tile (slice 8).
4. Android screens of the ways, the call and control buttons (slices 4, 5); no pictures of the first-start page and the card (slice 2).
5. Pixel 5: control of the own phone without a touch; whether `PROJECT_MEDIA` spares Android's question (if not, remove `VIDEO` and its text, as slice 6 says); pictures per second; both ways.
6. A friend's phone and a friend's row `Call` between two real devices (slice 7).
7. `Paste to clipboard` between real devices, and on a phone (slices 8, 9).
8. A code between two real devices: sent as a picture, loaded, pasted, opened as a link, shared to the phone, scanned (slices 10 to 12); `androidTest/QrPictureTest.kt` compiled, not run.
9. Profile pictures between real devices; crop gestures, encoding, rotation and notifications on a phone (slices 13 to 15).
10. Control link: `python3 .blocks/relay-check.py`, then Firefox and Chrome on a computer in the same network and on another one, a phone on mobile data, a touch screen; the notification question, Android's question, rotation, lock, a call during a link (slices 16, 17).
11. `site/` seen at 360 px and 1280 px after the 3.2.0 change.
12. `test_mdns` is left out of the suite run, as the plan says.
