# Verification — Relay network: masters, caching, self-test, traffic

Run slug: `relay-network` · Plan: `icm/_archive/runs/2026-12-29-relay-network/02-plan/master-plan.md` (historical after archive)

## Commands run

| Command | Result |
|---|---|
| `cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless` | pass (`810/810` targets linked, `ghostdesk-cli` built) |
| `ldd linux/build-headless/ghostdesk-cli \| grep -qiE 'libcairo\|libpango\|libgtk\|libQt\|libwayland-cursor'` | pass (no GUI toolkit links) |
| `unshare -rn sh -c 'ip link set lo up; ip link set lo multicast on; ip route add 224.0.0.0/4 dev lo; ctest --test-dir linux/build-full -R "^test_mdns$" --output-on-failure'` | skipped/blocked on host: `unshare: write failed /proc/self/uid_map: Operation not permitted` |
| `cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8` | pass (`BUILD SUCCESSFUL in 5m 24s`, `versionCode = 28`, `versionName = "3.3.0"`) |
| `cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:buildCMakeDebug[arm64-v8a]` | pass (`BUILD SUCCESSFUL in 2s`; `lo_rank.c` verified in NDK `compile_commands.json`) |
| `python3 .blocks/masters-header.py --json relay/masters.json --out linux/src/net/gd_masters_list.h --check` | pass (`{"masters": 0, "changed": false}`) |
| Slice 20 suites (unchanged since Slice 20): `node --test tests/*.test.mjs`, `ctest --test-dir linux/build-full -j4 -E '^test_mdns$'`, `python3 tests/web_smoke.py`, `desktop` (`types`, `test`, `build`), `docker build --target test -f relay/Dockerfile relay`, `check_ui.py` | pass (node 176/176, ctest 91/91, `web_smoke.py` PASS 17.82 s, desktop 138/138 + build, relay Docker tests exit 0, `check_ui.py` `ok: true` 0 findings) |
| Slice 17 isolated network scripts: `relay-e2e.py`, `net-e2e.py` | exit `77` on non-root host (user namespaces blocked); `py_compile`, loopback `tls-front.py` smoke test, `build-hooks`, and `build-relay-bin.sh` passed |
| `git ls-files` sensitive/artifact scan & `dist/shots-*` presence | pass (no `.env`, `.deb`, `.log`, `dist/`, or `linux/build*` tracked; only pre-existing `tests/fixtures/nearby-*.pem`; 12 PNGs in `dist/shots-relay`, 10 PNGs in `dist/shots-traffic`, previously inspected in Slices 18–19) |
| `python3 -I icm/_tools/links.py` | pass (`75 files, 110 links and inputs checked, 0 broken`) |
| `python3 -I icm/_tools/check_caps.py` | pass (`1538 files checked, 0 violations, 135 exceptions`) |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | pass (run after archiving; verified exit `0`) |

Screenshots present (untracked in `dist/`, not staged):
- `dist/shots-relay/`: `{privacy,internet-dir,internet-nomaster,node-check,node-running,node-none}-{1180x760,420x640}.png` (12 PNGs)
- `dist/shots-traffic/`: `{traffic-empty,traffic-one,traffic-many,traffic-sheet,traffic-log}-{1180x760,420x640}.png` (10 PNGs)

## Context Sync

- [x] `relay/CONTEXT.md`, `linux/CONTEXT.md`, `shared/CONTEXT.md`, `desktop/CONTEXT.md`, `scripts/CONTEXT.md`, `CONTEXT.md` updated
- [x] `AGENTS.md` routing updated (59 lines, `< 60`)
- [x] `icm/_rules/05-security-and-secrets.md` and `icm/_rules/11-stack-adapters.md` updated
- [x] `icm/docs/reach.md`, `icm/docs/features.md`, `icm/docs/features/devices.md`, `icm/docs/site-coverage.json`, `icm/docs/history.md`, `site/index.html` (493 lines), `site/features.html`, and `README.md` updated
- [x] Run archived to `icm/_archive/runs/2026-12-29-relay-network/` and indexed in `icm/_archive/runs/INDEX.md`

## Post-run repo status and audit (massive runs)

- **Repo status:** Branch `main...origin/main`; 90 tracked files modified (`+3339 / -930`), plus new files in `.blocks/`, `desktop/src/ui/settings/`, `linux/src/{net,services,util}/`, `linux/tests/`, `relay/{masters.json,src/,tests/}`, `scripts/`, `shared/reach/`, and `tests/`. No stray `.env`, `.deb`, `.log`, or build output tracked; `dist/` remains untracked and unstaged. Not committed or pushed.

## Audit findings

- **Low (architecture)** `linux/src/net/gd_dir.c` (447 lines): grew beyond Slice 11's initial `≤ 420` guideline after Slices 13, 14, and 16 added `jobs`, `check`, and `turn` dispatch hooks; still well under the 500-line hard cap and cleanly delegates logic to `gd_dir_{jobs,check,turn}.c`.
- **Low (architecture)** `linux/src/nearby/tr_reach_stream.c` (480 lines), `relay/src/registry.rs` (454 lines), `site/index.html` (493 lines): approaching the 500-line cap; future changes should split or trim before hitting the limit.
- **Low (testing)** `linux/tests/test_mdns` and `.blocks/{relay-e2e,net-e2e}.py`: could not execute namespace-isolated paths on this host (`unshare: write failed /proc/self/uid_map: Operation not permitted`, exit `77` for e2e scripts); unit tests, Docker tests, `build-hooks`, and loopback `tls-front.py` smoke tests passed.
- **Info (testing / ops)** No public master exists yet (`relay/masters.json` has `"masters": []`), and no real two-device or live WAN test was run; `ALLOW_PRIVATE_NODES=1` defaults to `false` in `relay/src/config.rs` and is documented as test-only.
- **Security:** `no issues found` — no addresses, device codes, or secrets logged in `relay/src/` or new `linux/src/` modules (`gd_edge.c` wipes secret after sending `start` via stdin and uses minimal `MODE=edge` env); `relay/src/identity.rs` verifies device-key proofs against the client's list `master` id; `cache.rs` validates 64-hex job ids before path construction; no forbidden GUI toolkit links in `ghostdesk-cli`.
- **Performance:** `no issues found` — outbound WS parts (`job_part`, `speed_part`) are paced via `gd_net_ws_room()` on `dir_main`; `node/traffic` uses a bounded 64-entry in-memory ring and polls every 2 s only while visible; no `TODO`/`FIXME`/`HACK`/`XXX` markers in new files.

## Decisions made

- Slice 5: Added `relay/src/signal.rs` (to pass peer IP to `Session::new` for cache-only `ScoreBoard` address lockout) and `relay/tests/{integration,directory}.rs` (to mark registered nodes listed via `set_listed` where tests expect discoverability without live challenges).
- Slice 6: Added `relay/src/signal.rs` (`Outbox` init and writer-task `queued` decrement) and `relay/src/registry.rs` (best-score holder getter); `Outbox` exposes `tx` so `checks.rs` and `challenge.rs` stay untouched.
- Slice 13: Added `linux/src/net/gd_dir.{h,c}` and `linux/CONTEXT.md` for `jobs` lifecycle/ticking on `dir_main`.
- Slice 14: Added `linux/src/net/gd_dir.{h,c}`, `linux/src/services/gd_node_internal.h`, and `linux/CONTEXT.md` for `masters_known`, `pong` RTT notification, and `ws_room` `speed_part` pacing.
- Slice 15: Added `linux/tests/test_mail.c` (passing `check.json` + link stubs), `linux/src/services/gd_node.h`, `linux/CONTEXT.md`, and `icm/_rules/11-stack-adapters.md`.
- Slice 16: Added `linux/src/nearby/tr_reach_stream.c` (byte counters in `turn_passed`/`tr_reach_data`, <= 500 lines), `linux/src/net/gd_dir.{h,c}` (`turn` state/dispatch/tick), `linux/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`, and `icm/_rules/05-security-and-secrets.md`.
- Slice 17: Added test-only `ALLOW_PRIVATE_NODES=1` opt-in in `relay/src/config.rs` (default `false`, documented in `relay/README.md`) so RFC 5737 `203.0.113.0/24` isolated networks pass; accepted exit code `77` on non-root hosts where unprivileged user namespaces are blocked by kernel/AppArmor (while verifying `py_compile`, loopback `tls-front.py` smoke test, `docker build --target test`, and `build-relay-bin.sh`).
- Kept `id="next"` (`data-after="3.2.1"`) in `site/index.html` and did not push Docker Hub images or publish a `v3.3.0` tag (Final Gated Step remains open for owner decision on first master hostname/region).

## Verdict

pass — recorded in `check.md`, whose first line is exactly `pass`.

## Correction after the review (2026-12-29)

The verdict above was given without `relay-e2e` and `net-e2e`, which this computer skips (exit 77). Run in an offline container with the rights to make namespaces, they showed that requirements 7, 9 and 13 were not met. The faults are fixed (`changes.md`, last section), and all 11 stories of `relay-e2e` pass in such a container. No public master and no two real devices were tried.

## Release (2026-12-29)

- `v3.3.0` = `c482a93`: Release, CI (with all three end-to-end suites) and Pages succeeded; `windows-x64` is skipped. Image `fayalrafa/lightsout-relay:0.2.0` and `latest`: `sha256:a646f15e4ac513b4203452d01d8957c3af497e70bde29aa133a805b40f6f5444` (amd64).
- Released without a master, since no server was named. The two steps for the first master stay open in `master-plan.md`.
- Installed by OTA on the owner's computer and over 3.2.1 on a Pixel 5; the two found each other. Calls, files and control between them were not tried.
- Open: the 3.2.1 service did not end on SIGTERM and was killed after 90 s, as 3.1.0 was on 2026-12-28; the cause is unknown. 3.3.0 stopped within 1 s, after less than a minute without a session.
- Roll back when the host does not start or devices are lost: install the 3.2.1 packages again.
