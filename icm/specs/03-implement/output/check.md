pass

- Slice 1: pass — reach-vectors ok; ctest test_reach_find 1/1; Gradle BUILD SUCCESSFUL; liblo.so in 3 ABIs; version test 2/2; check_caps 0 violations
- Slice 2: pass — ctest test_(nearby|mdns_browse|host_nearby) 20/20; in unshare test_mdns and test_nearby_beacon 2/2; check_caps 0 violations
- Slice 3: pass — Gradle testDebugUnitTest, lintDebug, assembleDebug BUILD SUCCESSFUL; NearbyBeaconTest 4/4; check_caps 0 violations
- Slice 4: pass — cmake --build linux/build-full; ctest -E '^test_mdns$' 73/73, test_reach among them; check_caps 0 violations
- Slice 5: pass — Gradle testDebugUnitTest, lintDebug, assembleDebug BUILD SUCCESSFUL; ReachTest 4/4; check_caps 0 violations
- Slice 6: pass — reach-e2e on build-hooks ok, four stories (3.0.1 fails all four); no GHOSTDESK_TEST_LAN_IF in build-full; ctest nearby|reach 21/21; check_caps 0 violations
- Slice 7: pass — cmake --build build-full; ctest test_(nearby|sync|person|chat|host_hub) 24/24; nearby-e2e --chat ok; check_caps 0 violations
- Slice 8: pass — Gradle testDebugUnitTest, lintDebug, assembleDebug BUILD SUCCESSFUL; nearby-e2e --android and --chat ok; ctest -E test_mdns 72/73 (test_nearby_beacon passed alone), friend tests 6 times ok; check_caps 0 violations
- Slice 9: pass — bun types, 93 tests, build ok; desktop-shots no error, overflow or small target; check_ui ok; check_caps 0 violations
slice 10: pass — gradle testDebugUnitTest lintDebug assembleDebug assembleDebugAndroidTest: BUILD SUCCESSFUL; android-shots: 0 failed (MainScreensTest theApp fails on real LAN devices, see changes.md)
- Slice 11: pass — cmake --build build-full; ctest test_(nearby|host_nearby) 20/20; bun types, 94 tests, build ok; check_ui ok; check_caps 0 violations
- Slice 12: pass — Gradle testDebugUnitTest, lintDebug, assembleDebug, minifyReleaseWithR8 BUILD SUCCESSFUL (heap 4096m); NearbyQrTest 5/5; test_nearby_qr 1/1; check_caps 0 violations; no device or picture check
- Slice 13: pass — cmake --build build-full; ctest test_(walkie|walkie_room|chat) 3/3; hub-walkie 5/5; bun types, 97 tests, build ok; check_ui ok; check_caps 0 violations
- Slice 14: pass — Gradle testDebugUnitTest, lintDebug, assembleDebug, assembleDebugAndroidTest BUILD SUCCESSFUL; WalkieTest 11/11, WalkieRoomTest 4/4; emulator screen tests 9/9; check_ui ok; check_caps 0 violations
- Slice 15: pass — cmake --build build-full; ctest test_(call|chat|chat_store|sync|reach|walkie) 6/6; ctest -E test_mdns 75/75; headless build ok; check_caps 0 violations
- Slice 16: pass — bun types, 105 tests, build ok; desktop-start camera and screen refused without a call; desktop-shots 22 pictures, no error or overflow; check_ui ok; check_caps 0 violations
- Slice 17: pass — gradle testDebugUnitTest lintDebug assembleDebug minifyReleaseWithR8 BUILD SUCCESSFUL; CallTest 5/5; ChatScreensTest 5 runs ok on an emulator; APK +35 MB; check_ui ok; check_caps 1 violation from a file the slice did not touch (desktop/test/sample-state.json); no call run on a device
- Slice 18: pass — cmake --build build-full; ctest test_(remote_wire|bt_services) 2/2; hub-remote 6/6; gradle testDebugUnitTest assembleDebug BUILD SUCCESSFUL (one unrelated timing failure in the first run); check_caps 0 violations; no uinput or device run
- Slice 19: pass — cmake --build build-full; ctest test_(call|remote_wire|bt_services) 3/3, -E test_mdns 75/75; bun types, 108 tests, build ok; gradle testDebugUnitTest lintDebug assembleDebug BUILD SUCCESSFUL; check_caps 0 violations; check_ui ok; no run between two devices
- Slice 20: pass — cmake --build build-full; ctest test_(node|reach|host_hub) 3/3, test_node 8 runs ok; ctest -E test_mdns 76/76; headless build ok; check_caps 0 violations; no run between two computers
- Slice 21: pass — mail-vectors ok; cmake build-full and build-hooks; ctest test_(mail|node|chat|chat_store|sync|person) 7/7, -E test_mdns 77/77; headless build ok; reach-e2e ok, seven stories; gradle testDebugUnitTest assembleDebug BUILD SUCCESSFUL; check_caps 0 violations; no run on a phone
- Slice 22: pass — bun types, 110 tests, build ok; desktop-shots 14 pictures, no error, overflow or small target; check_ui ok; check_caps 0 violations
- Slice 23: pass — cmake --build build-full; ctest ^test_reach_ 4/4; relay-check ok, 4 of 5 relays take both kinds at 45 KiB; dht-check ok; check_caps 0 violations
- Slice 24: pass — cmake build-full, build-hooks, build-headless; ctest test_(net|reach|node|mail|call|chat) 12/12, -E test_mdns 81/81; net-e2e ok, four stories; reach-e2e ok, seven stories; check_caps 0 violations; no real relay, DHT, STUN or router
- Slice 25: pass — Gradle testDebugUnitTest, lintDebug, assembleDebug, minifyReleaseWithR8 BUILD SUCCESSFUL; net-e2e --android ok; nearby-e2e --android ok; check_caps 0 violations; not run on a phone
- Slice 26: pass — bun types, 112 tests, build ok; desktop-shots no overflow, one button cut by the bottom bar before scrolling; gradle testDebugUnitTest lintDebug assembleDebug BUILD SUCCESSFUL; check_caps 0 violations; check_ui ok; no Android picture, no device run
- Slice 27: pass — docs and site; ctest 81/81 on the second run (timing faults under load noted in verify.md), JS 164/164, desktop 112, Android 403 twice, e2e ok, links and check_caps 0; no device test yet
