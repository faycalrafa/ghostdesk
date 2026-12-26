# Verification — GhostDesk v2.5.0

Status: pass
Date: 2026-12-26
Run: `2026-12-26-mesh-discovery-background-walkie-trackpad`

## Results

| Check | Result |
|---|---|
| `python3 -I icm/_tools/links.py` | Pass (59 files, 80 links, 0 broken) |
| `python3 -I icm/_tools/check_caps.py` | Pass (1105 files, 0 violations, 116 exceptions) |
| `node --experimental-default-type=module --test tests/*.test.mjs` | Pass (158/158) |
| `python3 tests/web_smoke.py` | Pass (16.93s, 0 errors) |
| Linux full build + CTest (`-E '^test_mdns$'`) | Pass (66/66; `test_nearby_pairing` passed on isolated rerun after CPU contention) |
| Linux headless build (`ghostdesk-cli`) | Pass (736/736 targets) |
| Desktop (`tsc --noEmit`, `bun test`, `bun run build`) | Pass (68/68 tests, clean build) |
| Android (`:app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8`) | Pass (309 unit tests incl. `NearbyMeshTest` & `WalkieTest.notificationReplyWorksOffScreenAndIgnoresScreenHide`, lint clean, R8 clean) |

## Notes

- `test_mdns` is run on CI runners (sandbox forbids `unshare -rn` and local host daemon binds port 5353).
- Post-push CI/Release/Pages watch and local `sabil` + `Pixel 5` sync follow in Step 7.
