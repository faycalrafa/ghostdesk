# Verification — Steady downloads, live screens without a call, a host that stops

Run slug: `downloads-and-live-screens` · Plan: `icm/specs/02-plan/output/master-plan.md` · Version: `3.4.0`

## Commands run

| Command | Result |
|---|---|
| `ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'` | **pass** — `100% tests passed, 0 tests failed out of 93` (`77.59 sec`) |
| `cmake --build linux/build-hooks` | **pass** — rebuilt 5 stale Slice 9 files (`tr_nearby_notify_access.c`, `gd_call*.c`) and linked `ghostdesk-cli` |
| `fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli` (offline privileged container) | **pass** — `{"ok": true}`: `lan` `0.6 s` `349.53 MB/s` (0 restarts); `slow256k` `71.6 s` `0.03 MB/s` max `0.8 s` (first `1.0 s`, 0 restarts); `slow128k` first `2.0 s` max `3.8 s` (0 restarts); `wan2m` `27.2 s` `0.23 MB/s` max `0.4 s`; `wan8m` `13.7 s` `0.92 MB/s` max `0.4 s`; `wan8mloss` `15.7 s` `0.80 MB/s` max `0.4 s`; `cut` `55.7 s` `0.23 MB/s` (0 restarts); `met` `4.6 s` `0.91 MB/s` (0 restarts) |
| `net-e2e.py --bin linux/build-hooks/ghostdesk-cli` (offline privileged container) | **pass** — `{"ok": true}`: `find` `19.9 s`, `code` `21.8 s`, `relay` `67.5 s`, `node` `73.7 s`, `off` `34.1 s` |
| `reach-e2e.py --bin linux/build-hooks/ghostdesk-cli` (offline privileged container) | **pass** — `{"ok": true}` (7/7): `two-nets` `15.4 s`, `no-multicast` `11.2 s`, `two-routers` `12.0 s`, `hotspot` `10.3 s`, `node-mail` `45.8 s`, `two-nodes` `48.8 s`, `node-pass` `21.2 s` (after `.blocks/reach-e2e.py:80` `b.start(); a.start()` ordering fix) |
| `(cd android && ./gradlew :app:testDebugUnitTest :app:lintDebug :app:minifyReleaseWithR8)` | **pass** — `BUILD SUCCESSFUL in 2m 16s` (non-blocking compiler warnings noted below) |
| `(cd desktop && bun install --frozen-lockfile && bun run types && bun test && bun run build)` | **pass** — `tsc --noEmit` exit 0, `145 pass / 0 fail`, `bun build.ts` ok (`main-b04cb4xg.js`, `main-txqnv6x8.css`) |
| `node --experimental-default-type=module --test tests/*.test.mjs` | **pass** — `176 pass / 0 fail` (`728.23 ms`) |
| `python3 -I icm/_tools/check_ui.py --base main --tokens ...` | **pass** — `{"ok": true, "count": 0, "findings": []}` |
| `python3 -I icm/_tools/links.py` | **pass** — `75 files, 110 links and inputs checked, 0 broken` |
| `python3 -I icm/_tools/check_caps.py` | **pass** — `1568 files checked, 0 violations, 135 exceptions` |
| `python3 -I icm/_tools/check_icm.py --require-clean-specs` | **pass** — exit `0` after archiving |

## UI screenshot inspection (`icm/_rules/15-ui-consistency.md` §7)

- **Desktop (`dist/shots-live/`, 18 PNGs inspected):** `devices`, `asking`, `window-only`, `controlled`, `bar-both`, `slow`, `ask-view`, `ask-control`, `refused` at `1180x760` and `420x640`. Match Obsidian Dark tokens and `CallPage`/`AskScreen` siblings; 60-character name wraps cleanly; `CallBar` stacks cleanly above `LiveBar`; `window-only` disables `Control` switch with explanation. Minor observations: `desk.liveSlow` repeats in header subtitle and `<Empty>` title (`LivePage.tsx:26,44`); `refused-1180x760.png` shows the devices page with only the headless mic toast (refusal toast not visible in capture). Desktop app is dark-theme only.
- **Android (`dist/shots-android/`, live + sibling PNGs inspected):** `live-open` (dark/light), `live-controlled`, `live-slow`, `live-window`, `live-both-bars` (360dp/font150), `live-long-font200` (360dp/font150), `live-ask-view`, `live-ask-control-light` (360dp/font150), beside siblings `sheet-own-360dp.png` and `sheet-friend-360dp.png`. Match tokens, `PageBar`, `Avatar`, `Switch`, `TextButton`, and `Question` dialogs; 60-char name ellipsizes cleanly with no overlap or clipping at 200% font scale.

## Context Sync

- [x] `linux/CONTEXT.md`, `android/CONTEXT.md`, `desktop/CONTEXT.md` updated (Slices 2, 3, 5, 7, 9, 10, 12, 13)
- [x] `icm/_rules/11-stack-adapters.md` updated (Slice 14)
- [x] `icm/docs/{reach,nearby-services,ui-kit,features,history}.md`, `icm/docs/features/{people,devices,host}.md`, `icm/docs/site-coverage.json`, `site/{index,features}.html`, `README.md` updated (Slices 1, 10, 12, 14)
- [x] Run archive to `icm/_archive/runs/2026-12-29-downloads-and-live-screens/` and `INDEX.md` row

## Post-run repo status and audit (massive run)

- **Repo status:** `main` with `116 files changed, 2676 insertions(+), 1361 deletions(-)` plus untracked Slice 1–14 new files and `icm/specs/` run artifacts. `git ls-files dist/ .env '*.env' '*.jks' '*.keystore' 'linux/build-*'` is empty; no secrets, `.env`, build output, or `dist/` files are tracked.
- **Medium — Build hygiene (`linux/build-full/CMakeCache.txt`, `linux/build-hooks/CMakeCache.txt`):** Stale cached `GHOSTDESK_VERSION` (`3.1.1` / `3.1.0`) despite `VERSION` = `3.4.0`; reconfigure cleanly before any local packaging (release CI builds fresh).
- **Low — Architecture/UI (`desktop/src/ui/live/LivePage.tsx:26,44`):** `desk.liveSlow` repeats in both the header status line and the `<Empty>` body title.
- **Low — Test capture (`dist/shots-live/refused-1180x760.png`):** Shows the mic-unavailable toast rather than the live refusal toast.
- **Low — Kotlin warnings (`android/.../chat/ChatFetch.kt:209,211`, `call/CallPeer.kt:69`, `live/LiveForegroundService.kt:69`):** Unnecessary `!!` assertions; deprecated `setFieldTrials` (also flagged for manual lip-sync check) and `stat_sys_phone_call`.
- **Low — Pre-existing Android screenshot test failures (`dist/shots-android/failed-{theApp,devices}-360dp.png`):** `theApp` sees live LAN devices (`nouhcc`/`faycal`) so `"No chats yet"` is absent; `devices` fails `"Add by link"` (and wraps `"Rea/dy"` at 360dp).
- **Security:** No issues found in diff scan (no secrets, hardcoded tokens, debug logs, or unguarded `TODO`/`FIXME` outside `.blocks/fetch-e2e.py` variable name `todo`).

## Decisions made (auto-proceed)

- **Slice 5b (`tr_reach` `given`-socket race fix):** Added `tr_nearby_route_t.given`, `tr_reach_dial_given`, and `tr_reach_given_target`; stopped `tr_reach_sync_routes` from publishing `r->given` before the `reach` channel opens so waiting chat messages cannot steal `g->fd`.
- **Slice 5c (`gd_chat_pace.c` first-step fix):** Removed `step_ms` initialization from `gd_pace_sent` and initialized `step_ms`/`step_from` on the first valid receipt in `gd_pace_got` so initial slow-start/RTT no longer collapses `wan2m` into stop-and-wait.
- **Slice 5d (full window utilization & `test_slow_link` assertion):** Shrunk `want = room` in `gd_chat_blob.c:send_paced` when `4096 <= room < want` to avoid quantizing away up to 16 KiB; removed the overly strict `p.window == 16384u` assertion in `test_chat_pace.c:test_slow_link` while keeping `pkt == 4096u` and `inflight <= 16384`.
- **Slice 8 (`lo_stream.c` `rx_minrto=300` & `!waited` guard):** Raised `rx_minrto` to `300` ms after `ikcp_nodelay(1, 20, 2, 1)` to stop spurious RTO storms (`wan8m` `0.78 -> 0.92 MB/s`, `wan8mloss` `0.79–0.80 MB/s`); guarded the 10 s `low_ms` refresh with `!waited` so saturated links do not inflate `snd_wnd`.
- **Slice 10/11 file list amendments:** Slice 10 left `leaving.ts` untouched (call/live tracked in `main.ts`) and documented Wayland portal picking as manual; Slice 11 amended `AppNav.kt:210`, `CallCapture.kt` (`resized`), `LinkForegroundService.kt:75`, `NearbyHub.kt:188`, made `CallEngine` lazy in `ScreenShare`, and stopped `live` in `CallDeclineReceiver`.
- **Slice 13 Pixel 5 deferral:** Automated checks passed; live Pixel 5 LAN `>= 25 fps` / `getStats` measurement was deferred because 3.3.0 release apps (`5eb5614f`) are still installed on the Pixel 5 and host.
- **`.blocks/reach-e2e.py:80` (`two-routers` start order):** Changed `a.start(); b.start()` to `b.start(); a.start()` so `outer` (`b`) is listening on port `7445` before `inner` (`a`) runs its one-shot `outer_main()` scan of `192.168.1.0/24`; all 7/7 `reach-e2e.py` stories then passed (`two-routers` `12.0 s`).

## Deferred / unmeasured manual checks

- Post-reboot real Linux Bluetooth adapter verification (`journalctl -k -b | grep -c 'kernel BUG'` = 0 with Pixel near, `systemctl --user restart app-ghostdesk` ≤ 10 s).
- Pixel 5 over LAN: `>= 25 fps` for 30 s scrolling with `getStats` (`framesPerSecond`, `jitterBufferDelay/jitterBufferEmittedCount`, `currentRoundTripTime`, `qualityLimitationReason`, `encoderImplementation`), 100 MB file transfer, concurrent call + live screen, single-app share.
- Voice/lip-sync listening check with deprecated `WebRTC-ForcePlayoutDelay/min_ms:0,max_ms:60/` in `CallPeer.kt:69`.
- Interactive KDE/GNOME Wayland window picker via Electron `desktopCapturer.getSources({ types: ['window'] })`.
- Pre-existing Android `MainScreensTest#theApp` and `MainScreensTest#devices` failures at 360dp (unrelated to `live`).

## Verdict

pass — all automated checks passed, including `reach-e2e.py` 7/7 after the `.blocks/reach-e2e.py:80` ordering fix. Run archived to `icm/_archive/runs/2026-12-29-downloads-and-live-screens/`.

## Second check before the push (2026-12-29)

- Rerun from fresh builds: Linux `93/93`, `test_mdns` alone in an isolated network, desktop `145`, web `176`, Android unit tests and lint, `fetch-e2e`, `net-e2e`, `reach-e2e`: pass. `reach-e2e` `two-routers` timed out once while three suites ran at the same time, and passed 5 of 5 after that.
- **Fixed — control of a shared window (R21):** a question for control that came before the window was shared could still be answered with yes, and on Android control already given went on after a change to a window. `gd_call_page.c:question_action` and `CallService.say`/`media` now refuse and end it; `test_call.c:test_friend_computer` and `LiveTest.aWindowNeverGivesControl` failed before.
- Known limit: Android reports only the size of what is captured, so one app that fills the whole display counts as `screen` (`ScreenShare.matchesDisplay`). The owner's yes to control is still needed.
- Not done: the manual checks above, and the release (`id="next"` stays on the site, so the push does not publish).
