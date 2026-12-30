pass
- Slice 1 — Versions, contracts R22 to R25: pass (`node --test tests/*.test.mjs` → fail 0, `links.py` → 0 broken, `test_sync` × 10 → 10/10 ok, `check_caps.py` → 0 violations)

- Slice 2 — Peers, credentials, open doors, log: pass (`docker build --target test -f relay/Dockerfile relay` → exit 0, `peers::private_peers_are_refused` → ok, `check_caps.py` → 0 violations)
- Slice 3 — Who is let in: pass (`docker build --target test -f relay/Dockerfile relay` → exit 0, `check_caps.py` → 0 violations)
- Slice 4 — Limits for each device: pass (`docker build --target test -f relay/Dockerfile relay` → exit 0, `limits::cost` → 3.24ms/s, `check_caps.py` → 0 violations)
- Slice 5 — Knocks through the server: pass (`docker build --target test -f relay/Dockerfile relay` → exit 0, `check_caps.py` → 0 violations)
- Slice 6 — TURN inside a WebSocket: pass (`docker build --target test -f relay/Dockerfile relay` → exit 0, `check_caps.py` → 0 violations)
- Slice 7 — Home relays under the same rules: pass (`RELAY_TEST` → exit 0, `LINUX_TEST` → 93/93 passed, `DESKTOP_TEST` → 146 pass/0 fail + build ok, `check_caps.py` → 0 violations)
- Slice 8 — TURN client in `shared/reach`: pass (`LINUX_TEST` → 94/94 passed, `test_reach_*` → ok, ASan+UBSan `test_reach_turn` → ok, `check_caps.py` → 0 violations)
- Slice 9 — Several ways for one stream: pass (`LINUX_TEST` → 94/95 on full run + `test_reach_ways` fixed & passed, ASan+UBSan `test_reach_stream` & `test_reach_ways` → ok, `reach-vectors.py` → ok/unchanged, `check_caps.py` → 0 violations)
- Slice 10 — Linux: link over the relay: pass (`LINUX_TEST` → 96/96 passed, `HOOKS_BUILD` → ok, `net-e2e` offline container → `{"ok": true}` (find/code/relay/node/off), `test_reach_ways.c` trimmed to 474 lines, `check_caps.py` → 0 violations)

- Slice 11 — Linux: servers, knocks, own server: pass (`LINUX_TEST` → 96/97 + `test_servers` fixed & passed, `test_{servers,masters,dir,dir_jobs,net,net_relay,node_check}` → 7/7 passed, `gd_dir.c` 397 lines < 420, `check_caps.py` → 0 violations)

- Slice 12 — Android: client of a master: pass (`ANDROID_TEST` → BUILD SUCCESSFUL, `liblo.so` host build → ok, `check_caps.py` → 0 violations)
- Slice 13 — Android: mailbox: pass (`ANDROID_TEST` → BUILD SUCCESSFUL, `net-e2e --android` → `{"ok": true}`, `check_caps.py` → 0 violations)
- Slice 14 — Android: link over the relay: pass (`ANDROID_TEST` → BUILD SUCCESSFUL, host `liblo.so` → ok, `net-e2e --android` → `{"ok": true}` (36.7s), `check_caps.py` → 0 violations)
- Slice 15 — Relay for calls and live screens: pass (`ANDROID_TEST` → BUILD SUCCESSFUL, `LINUX_TEST` → 97/97 passed, `DESKTOP_TEST` → 146 pass/0 fail + build ok, `check_caps.py` → 0 violations)

- Slice 16 — Android: page `Servers`: pass (`ANDROID_TEST` → BUILD SUCCESSFUL, `check_ui.py --base HEAD` → `{"ok": true}`, `check_caps.py` → 0 violations, `links.py` → 0 broken; on-device `UI_CHECK` screenshots not captured — pending `04-verify`)
- Slice 17 — Desktop: page `Servers`: pass (`DESKTOP_TEST` → 147 pass/0 fail + build ok, `LINUX_TEST` → 97/97 passed, `check_ui.py --base main` → `{"ok": true}`, `words/*.json` split to `words/extra/*.json` (494 / 32 lines), `check_caps.py` → 0 violations)
- Slices 18 to 21: pass (results in `../04-verify/verify.md`)
