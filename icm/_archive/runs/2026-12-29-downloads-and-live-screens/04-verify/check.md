pass
downloads-and-live-screens (Slices 1-14, v3.4.0) verified:
- ctest (`-E '^test_mdns$'`): pass (93/93, 77.59 s)
- cmake --build linux/build-hooks: pass
- fetch-e2e.py (offline privileged container): pass ({"ok": true})
- net-e2e.py (offline privileged container): pass ({"ok": true})
- reach-e2e.py (offline privileged container): pass (7/7 {"ok": true}, after `.blocks/reach-e2e.py:80` `b.start(); a.start()` fix)
- Android (`:app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8`): pass
- Desktop (`bun install --frozen-lockfile && bun run types && bun test && bun run build`): pass (145/145)
- JS tests (`node --experimental-default-type=module --test tests/*.test.mjs`): pass (176/176)
- check_ui.py: pass (0 findings)
- links.py / check_caps.py / check_icm.py --require-clean-specs: pass (exit 0)
