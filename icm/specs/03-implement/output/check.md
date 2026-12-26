pass
slice 1: pass — `version.test.mjs`, `py_compile`, `testDebugUnitTest assembleDebug assembleDebugAndroidTest`, check_caps, links: exit 0; `NearbyOwnerTest` and `NearbyAutoTest` 15 of 15 on an emulator; `phone-shots` ran on the emulator only, the phone is left to slice 23
slice 2: pass — the five suites of the slice and all of `tests/*.test.mjs` (157), `minify-web.py --check`, check_caps, links: exit 0
slice 3: pass — `testDebugUnitTest assembleDebug`, `minifyReleaseWithR8` (bridge methods keep their names), check_caps, links: exit 0; `RemoteScreensTest.gamepad` on an emulator at font scale 1.0 and 1.5
slice 4: pass — `testDebugUnitTest assembleDebug`, check_caps, links: exit 0; `RemoteScreensTest.remote` and its pictures on an emulator
slice 5: pass — `testDebugUnitTest assembleDebug`, `minifyReleaseWithR8`, check_caps, links: exit 0; `RemoteScreensTest` (3), `AccountScreensTest` and `NearbyDialogTest` on an emulator
slice 6: pass — `testDebugUnitTest assembleDebug`, check_caps, links: exit 0; `MainScreensTest` and `AccountScreensTest` on an emulator, pictures looked at
slice 7: pass — `testDebugUnitTest assembleDebug`, check_caps, links: exit 0; `MainScreensTest` (2) on an emulator; gesture navigation by hand is left to slice 23
slice 8: pass — `testDebugUnitTest assembleDebug` (with `WalkieTest`, `InviteRowsTest`), check_caps, links: exit 0; `WalkieScreensTest` (3) and `MainScreensTest` (2) on an emulator, pictures looked at
slice 9: pass — `testDebugUnitTest assembleDebug` (with `SharePathTest`), check_caps, links: exit 0; `MainScreensTest` (3) on an emulator, pictures looked at; choosing a real folder is left to slice 23
slice 10: pass — `testDebugUnitTest assembleDebug` (with `RouteTest`), check_caps, links: exit 0; `grep SettingsSheet` finds nothing; `MainScreensTest` (5) and `AccountScreensTest` (5) on an emulator, pictures looked at; the pages on a television are not tried
slice 11: pass — `testDebugUnitTest assembleDebug` (with `DeviceSheetTest`), check_caps, links: exit 0; `MainScreensTest` (`deviceSheet`, `soundAndCast`, `devices`) and `RemoteScreensTest.keyboard` on an emulator, pictures looked at; real sound and casts are left to slice 23
