pass
slice 1: pass — links.py, check_caps.py, check_icm.py exit 0; the old "every new or changed feature" sentence is gone
slice 2: pass — template links.py, check_caps.py, check_icm.py exit 0; grep for ghostdesk|7442 in template rules finds nothing
slice 3: pass — ghost-svg --check ok (17 moods, 17 rows); 17 assets; template links.py, check_caps.py, check_icm.py exit 0
slice 4: pass — ghost, version and i18n tests 8/8; links.py, check_caps.py, check_icm.py exit 0; full JS suite 103/104 (site version test waits for slice 44)
slice 5: pass — gradlew :app:testDebugUnitTest --tests NearbyScreensTest :app:assembleDebug exit 0
slice 6: pass — full and headless builds exit 0; ctest test_panel_nearby 1/1 passed
slice 7: pass — full and headless builds exit 0; ctest test_cli_link, test_panel_nearby 2/2 passed; QR grep finds nothing
slice 8: pass — gradlew :app:testDebugUnitTest --tests UrlParserTest :app:assembleDebug exit 0; QR grep finds nothing
slice 9: pass — full and headless builds exit 0; ctest test_nearby_wire, test_nearby_service_wire 2/2 passed; links.py, check_caps.py, check_icm.py exit 0
slice 10: pass — full and headless builds exit 0; ctest test_nearby_channel, test_nearby_access, test_nearby 3/3 passed; ASan and TSan clean
slice 11: pass — gradlew :app:testDebugUnitTest (NearbyServiceWireTest, NearbyChannelTest, NearbyTest) :app:assembleDebug exit 0; all unit tests exit 0; links.py, check_caps.py, check_icm.py exit 0
slice 12: pass — full and headless builds exit 0; ctest test_nearby_friends, test_nearby_trust, test_nearby_access, test_nearby_channel 4/4 passed; links.py, check_caps.py exit 0
slice 13: pass — gradlew :app:testDebugUnitTest (NearbyFriendsTest, HubDevicesTest, NearbyPromptTest) :app:assembleDebug exit 0; all unit tests and :app:compileDebugAndroidTestKotlin exit 0; links.py, check_caps.py exit 0
slice 14: pass — full and headless builds exit 0; ctest test_host_hub, test_host_nearby, test_peers_auth 3/3 passed; all ctest but test_mdns passed; ASan and TSan clean on the host tests; links.py, check_caps.py exit 0
slice 15: pass — node tests hub, i18n passed; full and headless builds exit 0; ctest test_panel_nearby 1/1 passed; minify-web.py self-test and check, links.py, check_caps.py exit 0
slice 16: pass — full and headless builds 0 warnings; ctest test_chat|test_nearby_channel 2/2; full suite 45/46 (test_mdns fails, links none of the changed files); check_caps.py, links.py ok
slice 17: pass — node tests hub-chat, i18n passed; minify-web.py --check, check_caps.py, links.py exit 0
slice 18: pass — gradlew :app:testDebugUnitTest (ChatTest 4, NearbyChannelTest 6) :app:assembleDebug exit 0; all unit tests and :app:compileDebugAndroidTestKotlin exit 0; links.py, check_caps.py exit 0
slice 19: pass — full and headless builds exit 0; ctest test_remote_wire|test_gamepad|test_input_xkb 3/3; also test_chat and the host and nearby tests passed, ASan clean on test_remote_wire; node hub and i18n 11/11; links.py, check_caps.py ok
slice 20: pass — node tests hub-remote, i18n 8/8; hub and gamepad tests, minify-web.py --check, links.py, check_caps.py ok; hub-shots no errors; after the memmove guard both builds exit 0, ctest test_chat 1/1
slice 21: pass — gradlew :app:testDebugUnitTest --tests RemoteWireTest :app:assembleDebug exit 0; all unit tests and :app:compileDebugAndroidTestKotlin exit 0; links.py, check_caps.py exit 0
slice 22: pass — gradlew :app:testDebugUnitTest --tests GamepadStateTest, ControllerStateTest :app:assembleDebug exit 0; screen not run on a device
slice 23: pass — gradlew :app:testDebugUnitTest --tests RemoteTargetTest :app:assembleDebug exit 0; all unit tests and :app:compileDebugAndroidTestKotlin exit 0; links.py, check_caps.py exit 0; not run on a device
slice 24: pass — gradlew :app:testDebugUnitTest --tests HidReportsTest :app:assembleDebug exit 0; all unit tests, :app:compileDebugAndroidTestKotlin and :app:lintDebug exit 0; links.py, check_caps.py exit 0; not run on a device
slice 25: pass — full and headless builds exit 0; ctest test_jitter 1/1; virtual-device loopback (no hardware) ok; check_caps.py, links.py ok
slice 26: pass — full and headless builds exit 0; ctest test_walkie_room, test_walkie 2/2 passed (10 repeats); test_chat, test_remote_wire, host tests ok; ASan and TSan clean; check_caps.py, links.py ok
slice 27: pass — node tests hub-walkie, i18n 8/8; all hub tests, minify-web.py --check, links.py, check_caps.py ok; hub-shots no errors or overflow
slice 28: pass — gradlew :app:testDebugUnitTest --tests WalkieTest :app:assembleDebug exit 0 (5 tests, 5 repeats); all unit tests, :app:compileDebugAndroidTestKotlin, :app:lintDebug exit 0; check_caps.py, links.py, check_icm.py ok; not run on a device
slice 29: pass — gradlew :app:testDebugUnitTest --tests WalkieTest :app:assembleDebug exit 0; all unit tests, :app:compileDebugAndroidTestKotlin, :app:lintDebug exit 0; check_caps.py, links.py ok; not run on a device
slice 30: pass — both builds exit 0; ctest test_share_fs and test_share 2/2 passed (also under ASan/UBSan); full suite without mdns 50/50
slice 31: pass — node tests hub-folders, i18n 10/10 (all hub tests ok); both linux builds, ctest test_share_fs and test_share 2/2; minify-web.py --check, links.py, check_caps.py ok; hub-shots no errors or overflow
slice 32: pass — gradlew :app:testDebugUnitTest --tests FolderTest :app:assembleDebug exit 0 (6 tests, 3 reruns); all unit tests, :app:compileDebugAndroidTestKotlin, :app:lintDebug exit 0; check_caps.py, links.py, check_icm.py ok; not run on a device
slice 33: pass — gradlew :app:testDebugUnitTest --tests FolderTest :app:assembleDebug exit 0; all unit tests, :app:compileDebugAndroidTestKotlin, :app:lintDebug exit 0; check_caps.py, links.py ok; not run on a device
slice 34: pass — both linux builds exit 0; ctest test_av and test_jitter 2/2 passed (test_av also 10 repeats); full suite without mdns 51/51; check_caps.py, links.py, check_icm.py ok; no real camera, loopback or sound tried
- Slice 35: pass — `gradlew :app:testDebugUnitTest --tests com.ghostdesk.android.AvTest :app:assembleDebug` exit 0 (all unit tests too)
- Slice 36: pass — node hub-av, i18n 7/7; `gradlew :app:testDebugUnitTest --tests com.ghostdesk.android.AvTest :app:assembleDebug` exit 0; RemoteTargetTest, minify-web.py --check, check_caps.py, links.py ok; not run on a device
- Slice 37: pass — both linux builds exit 0; ctest test_cast_relay 1/1 passed (also 20 repeats, ASan/UBSan, TSan); check_caps.py, links.py, check_icm.py ok; loopback only
- Slice 38: pass — build-full and build-headless ok; ctest test_cast, test_cast_relay 2/2; hls.js SHA-256 matches THIRD_PARTY.md; node tests/cast-player.test.mjs 2/2.
slice 39: pass — node cast-player test, full and headless builds exit 0; ctest test_cast, test_cast_relay 2/2 passed
slice 40: pass — node stream-health, hud, i18n, codec-sdp tests 26/26; minify-web.py --check, check_caps.py, links.py exit 0
slice 41: pass — tailrtc openssl build, ctest 9/9 (30 more runs ok); linux build-full exit 0
slice 42: pass — full and headless builds exit 0; ctest 5/5 (host_route, host_media_wire, tailscale, peers_auth, host_nearby)
slice 43: pass — full and headless builds exit 0; ctest test_service, test_update_check 2/2 passed; bash -n exit 0; links.py, check_caps.py, check_icm.py exit 0; update command keeps the enabled state (systemctl --root, 4 cases)
slice 44: pass — full and headless builds exit 0; ctest test_service, test_ota, test_session_env, test_panel_nearby 4/4 passed; ghostdesk-host grep clean; test_update_check, check_caps.py, links.py, check_icm.py ok; no real systemctl used, hand-over not run live
slice 45: pass — full and headless builds exit 0; ctest test_portal_pipewire, test_host_hub, test_local_auth, test_service 4/4 passed; bash -n install.sh exit 0; no permission window opened, authorize not run live
slice 46: pass — gradlew :app:testDebugUnitTest (MachineMergeTest, HubDevicesTest, HubConnectTest) :app:assembleDebug exit 0
slice 47: pass — gradlew :app:testDebugUnitTest (MachineRouteTest, HubConnectTest) :app:assembleDebug exit 0
slice 48: pass — gradlew :app:testDebugUnitTest (AvTest) :app:assembleDebug exit 0
slice 49: pass — full and headless builds exit 0; ctest test_nearby_channel, test_chat 2/2 passed; gradlew :app:testDebugUnitTest (NearbyChannelTest 7, ChatTest 6) :app:assembleDebug exit 0
slice 50: pass — full and headless builds exit 0; ctest 5/5, 0 failed; gradlew WalkieTest, NearbyChannelTest, assembleDebug BUILD SUCCESSFUL
slice 51: pass — full and headless builds exit 0; ctest test_voice, test_walkie, test_walkie_room 3/3 passed; headless ldd has no opus; links.py, check_caps.py ok
slice 52: pass — gradlew :app:testDebugUnitTest (WalkieTest 8) :app:assembleDebug :app:compileDebugAndroidTestKotlin exit 0; WalkieCodecTest not yet run on a device
slice 53: pass — full and headless builds exit 0; ctest test_share, test_share_fs, test_av 3/3 passed; TSan test_share, test_av 2/2 passed, no report
slice 54: pass — full build and ctest test_nearby_pairing x3; gradlew lintDebug minifyReleaseWithR8; ci.yml parses; all exit 0; Windows tests not run yet (first run is in CI)
slice 55: pass — site and version tests 4/4; links.py, check_caps.py, check_icm.py exit 0; QR grep finds nothing
