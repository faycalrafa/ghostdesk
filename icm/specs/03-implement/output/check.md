pass

- Slice 1: pass — reach-vectors ok; ctest test_reach_find 1/1; Gradle BUILD SUCCESSFUL; liblo.so in 3 ABIs; version test 2/2; check_caps 0 violations
- Slice 2: pass — ctest test_(nearby|mdns_browse|host_nearby) 20/20; in unshare test_mdns and test_nearby_beacon 2/2; check_caps 0 violations
- Slice 3: pass — Gradle testDebugUnitTest, lintDebug, assembleDebug BUILD SUCCESSFUL; NearbyBeaconTest 4/4; check_caps 0 violations
- Slice 4: pass — cmake --build linux/build-full; ctest -E '^test_mdns$' 73/73, test_reach among them; check_caps 0 violations
- Slice 5: pass — Gradle testDebugUnitTest, lintDebug, assembleDebug BUILD SUCCESSFUL; ReachTest 4/4; check_caps 0 violations
