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
slice 12: pass — both Linux builds, `test_png`, `test_host_still`, check_caps, links: exit 0; no picture of a real screen was taken
slice 13: pass — `test_{screen,av,bt_services,host_hub}`, full CTest without `test_mdns` 65 of 65 one at a time, sanitizers for the new tests; no real portal, notification or second device
slice 16: pass — `types`, `bun test`, `build`; `desktop-start` against a fake host: sandbox on, no Node in the page, key in neither page nor log
slice 17: pass — `types`, 16 tests, `build`, `i18n.test.mjs`; `desktop-shots` at three sizes without error, overflow or small target
slice 18: pass — `types`, 29 tests, `build`, `desktop-shots`; pictures only from a fake host
slice 19: pass — `types`, 43 tests, `build`, `desktop-shots`
slice 20: pass — `types`, 61 tests, `build`, `desktop-shots` also in German, French and Japanese; nothing against a real host, systemd, controller or screen reader
slice 21: pass — both Linux builds, CTest without `test_mdns`, `desktop-deb` with install, upgrade, removal and failures under `fakeroot`; not tried: a real installation, the packaged `chrome-sandbox`, X11, arm64, the workflows
slice 14: pass — `testDebugUnitTest assembleDebug` (with `ScreenServiceTest`), `lintDebug`, check_caps, links: exit 0; `ScreenPictureTest` (2) and `MainScreensTest.settings` on an emulator, pictures looked at; no picture between two real devices, nor from or to a computer
slice 15: pass — `testDebugUnitTest assembleDebug` (with `PictureWordsTest`), check_caps, links: exit 0; `ScreenPictureTest` and `MainScreensTest` (11, and 2 at font scale 1.5) on an emulator, pictures looked at
slice 22: pass — `tests/*.test.mjs` 157 of 157, links, check_caps, check_icm: exit 0
slice 23: pass — CTest 66 and 64, `test_mdns` alone, TailRTC 9, Android 297 (1 skipped) with lint and R8, web 157, web smoke, desktop 62, emulator screens 25 and 8 at font scale 1.5; part of the device pass, see `04-verify`
