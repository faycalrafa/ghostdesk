pass
- Web JS: `node --experimental-default-type=module --test tests/*.test.mjs` — 157/157 passed, 0 failed
- Web smoke: `python3 tests/web_smoke.py` — PASS (17.64s, 0 console/page/HTTP errors)
- Linux CTest: `ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'` — 65/65 passed (65.75s); `unshare -rn` returned EPERM in sandbox (CI runs `test_mdns` isolated)
- Binary deps: `linux/build-full/ghostdesk` and `linux/build-headless/ghostdesk-cli` free of `libcairo`/`libpango`/`libwayland-cursor`
- TailRTC: 9/9 passed (1.74s)
- Desktop: `bun install --frozen-lockfile && bun run types && bun test && bun run build` — 68/68 passed (5302 expects); `ghostdesk-desktop_2.4.0_amd64.deb` verified (`ok: true`, 89734392 bytes)
- Android: `:app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8` — BUILD SUCCESSFUL
- ICM tools: `links.py` (62 files, 80 links, 0 broken), `check_caps.py` (1101 files, 0 violations, 116 exceptions)
