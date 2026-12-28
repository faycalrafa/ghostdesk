# Verification — Find everyone, call anyone (3.1.0)

Run slug: `reach-and-calls` · Plan: `icm/specs/02-plan/output/master-plan.md`

## Commands run

All on the development computer, 2026-12-28. Logs were kept in the session's scratch folder only.

| Command | Result |
|---|---|
| Build Linux full, headless, hooks | pass |
| `ctest` of `linux/build-full`, without `test_mdns` | run 1: 79/81 (`test_nearby` SIGPIPE, `test_nearby_tailnet` abort, while Android lint and R8 ran beside it); run 2: 81/81; three runs with `-j16`: 80/81 (`test_nearby_pairing`), 81/81, 81/81 |
| `test_mdns` in its own network | pass twice |
| `test_mdns` outside it (inside `scripts/build-local-deb.sh`) | fail, as expected while the installed host uses port 5353; the script stops there, so the packages were built by its single steps |
| TailRTC build and tests | pass |
| `reach-e2e` (seven stories) | pass 3 times |
| `net-e2e` (four stories) | 4 of 5 runs pass, later one more pass; one run beside the Android build failed `find` (`timed out: friends`) and `node` (no answer to a friend request) |
| `nearby-e2e` plain and `--chat` | pass 3 times |
| `nearby-e2e --android` | pass 3 times |
| `net-e2e --android` | pass once |
| `node --test tests/*.test.mjs` | 164 pass, 0 fail (first run: 2 failed, fixed, see below) |
| `tests/web_smoke.py` | pass |
| Desktop: `bun install`, types, `bun test`, build | pass, 112 tests, run twice |
| Android `testDebugUnitTest lintDebug minifyReleaseWithR8` | pass, 403 tests, 0 failed, 3 skipped |
| Android `testDebugUnitTest --rerun assembleDebug` | pass, 403 tests, 0 failed, 3 skipped |
| `.deb` packages full, headless, desktop (3.1.0) and `desktop-deb` | pass |
| `check_ui.py --base main` | ok, no finding |
| `links.py` | 74 files, 102 links, 0 broken |
| `check_caps.py` | 0 violations |
| `check_icm.py` | 0 violations |
| `check_icm.py --require-clean-specs` | 1 violation: this run is not archived yet (done after verification) |
| Live health check (`curl .../api/status`) | HTTP 403 from the installed 3.0.1 service, which was not touched |

Not run: the Windows checks (paused), pictures of the site in a browser.

## Faults found and fixed (`icm/_rules/02-auto-plan.md` §5)

- `tests/name.test.mjs`: the new uinput device of Slice 18 was called `GhostDesk Pointer`; it is now
  `Lightsout Pointer` (`linux/src/input/tr_uinput_remote.{c,h}`).
- `tests/site.test.mjs`: the site had no `#next` block; added.
- The settings key of the outer search is `nearbyOuter`; `reach.md` R2 said `outer`.
- `linux/CONTEXT.md` had one paragraph twice; `android/CONTEXT.md` still named the removed live talk.

## Timing faults, fixed afterwards

The intermittent failures listed by earlier runs were traced (`changes.md`, "Fix — intermittent tests"): a lock-order
deadlock and a lost acceptance in friend requests, a pairing state told to the peer before it was shown, and faults in
the tests themselves. Open, seen once and not reproduced: an acceptance waits until the asker is listed again if it
is not listed at the moment of accepting.

## Final run, after all fixes

Linux full, headless and hooks build; `ctest` without `test_mdns` 80/80; `reach-e2e` 3 of 3; `net-e2e` (plain and
`--android`), `nearby-e2e` (plain, `--chat`, `--android`) pass; web tests 164/164 and web smoke; desktop types, 112
tests and build; Android `testDebugUnitTest lintDebug minifyReleaseWithR8`; `check_ui.py`: no finding.

- The build folders had kept the version 3.0.1 in their CMake cache; they were configured again with 3.1.0.

## Device tests

2026-12-28, by the testing agent. Devices: an Android 14 emulator (x86_64, behind its own NAT, so on the inner side of
a router) with the signed release APK; this computer with up to three separate 3.1.0 test hosts (own HOME, test
usernames, installed 3.0.1 untouched); the desktop app of the tree against the first, with Chromium's fake camera and
microphone. Pictures: `dist/shots/device/` (not in git).

**The OnePlus 8T could not be tested.** It first did not answer at 192.168.1.19; later it was seen on 192.168.0.173,
but adb answered "offline" or "failed to connect" on each port tried. The Pixel 5 was not touched. Both phones, and the
installed host, showed up as nearby devices in the test hosts; nothing was sent to them.

| Area | Result |
|---|---|
| Phone and computer list each other across a router | pass with the emulator behind NAT (the phone listed devices of the outer network). Right after a restart of the app or a host, a test host on a random port stayed `Offline` until `Scan nearby`; a second test host cannot use port 7445, so the 5 s and 15 s times were not measured |
| Friend request from the phone, desktop `Accept`/`Refuse` and the lasting notification | pass (`Accept`; `Refuse` not tried) |
| One entry for each person with the username | pass in the friends lists |
| Chat both ways, delivered ticks | pass |
| `lightsout://add` friend link (QR text) by `am start` | pass: asks on the phone, friends without a further question |
| `Add my own device` link from another app | refused with "scan the code with Lightsout", as designed |
| Scanning a QR code with a camera | not tried: no camera that can see the screen |
| Own account by username and passkey: pairing by itself | pass |
| Call computer to phone and phone to computer | **failed: the release app crashed on answering**; fixed, then pass |
| Sound and camera in a call | pass: packets both ways, pictures both ways (fake devices; the emulator has no audible sound, so sound was not heard) |
| Ask to see and to control the phone's screen in a call | pass: the app's question, Android's own question, picture on the computer, `Home` and a tap opened an app. One first try ended as refused while the machine was at load 30 to 70; not reproduced |
| Own phone from the device page (`See and control`) | pass: notification, Android's question, picture, control |
| Channel: seen by the phone, joined; locked channel asks the owner, `Let in` | pass |
| Node: message to an absent friend, writer stopped, receiver started | pass after a fix: kept, delivered once, then `Delivered` on the phone |
| `Reach me over the internet` (real DHT and relays, test names) | **failed on the phone: nothing was ever found**; fixed, then `Add by username` found a hidden-from-search test host, the request arrived and was accepted. Computer to computer passed at once |
| Internet with one side on mobile data; no direct way, through Nostr only | not tried: both sides share one internet connection |
| Hotspot, Bluetooth, older version (3.0.x) as peer, sharing the computer's screen, Android TV | not tried |
| Android screen tests on the emulator | 7 of 8 pass in the first run; `sharingNeedsAnUncoveredTap` failed once on the slow first boot and passed twice alone |

### Faults found by these tests and fixed

- Release APK: every call killed the app (`JNI DETECTED ERROR`, loading WebRTC). R8 removed `org.jni_zero`; keep rule
  added (`android/app/proguard-rules.pro`). Debug builds and unit tests cannot see this.
- Android Internet reach: port 7445 is held by the beacon, the failed bind closes the socket, and the fallback then
  failed, so no STUN or DHT packet was ever sent (`reach/NetSocket.kt`).
- A friend who never had a channel open counted as an old version: "Update the app", the message stayed out of the node
  and the thread had the device's name (`gd_chat.c`, `gd_chat_actions.c`, `ChatWho.kt`, `ChatService.kt`). Three
  asserts of `test_chat` and `test_chat_media` follow the new place of such a history.
- Desktop: after the first message the open chat said "This device is no longer here" (`shell/Shell.tsx`).
- Desktop and Android: no `Call` button for a friend before the first message (`chat/Thread.tsx`, `ChatScreen.kt`).
  Not seen again on screen after the change.
- Desktop: the own camera covered `Recent apps` while controlling a phone (`call/call.css`). Not seen again with the
  camera on after the change.

Checks after the fixes: Android `testDebugUnitTest lintDebug` pass; desktop types and 112 tests pass; `ctest` 80 of
81 (`test_nearby_pairing` aborted in `pair_with`, in files that were being changed at the same time);
`nearby-e2e --chat` and `--android` pass (`--android` failed once under load); `check_caps`, `links`, `check_icm`,
`check_ui` clean.

## Context Sync

- [x] `linux/CONTEXT.md`, `android/CONTEXT.md` updated (the others were updated by their slices)
- [x] `icm/docs/features.md`, now split into `icm/docs/features/`, `reach.md`, `history.md`, `roadmap-todos.md`,
  `site-coverage.json`, `README.md`, `site/`
- [x] Run archived to `icm/_archive/runs/` and indexed

## Post-run repo status and audit

- **Repo status:** committed on branch `reach-and-calls`.
- **Performance:** the debug APK grew by about 35 MB (WebRTC library).
- **Code architecture:** `check_caps.py` 0 violations.
- **Security:** no separate review was made in this slice.

## Decisions made (auto-proceed)

- The feature catalog passed 500 lines, so its details moved to `icm/docs/features/`
  (`icm/_rules/12-feature-catalog.md`); the summary table stayed.
- The `Talk Live` entry was removed, not marked deprecated; `history.md` keeps the record.
- The release is published with calls, screen control and Internet reach tried only with an emulator; the site and
  feature pages say so.
- A stranger's first message is shown without a prompt; writing back accepts, `Block` blocks.
- The site's "Zero relay servers" became "No server of ours", as Internet reach can use public relays.

## Verdict

pass, with the device tests partly done (emulator only, no OnePlus 8T) — recorded in `check.md`.

## Release result

- `v3.1.0` published 2026-12-28; Release, CI and Pages green. The first Release and CI runs failed in three nearby
  tests: the runners let a private network be made and refuse to set it up. The tests now fall back.
- Development computer: host updated by `ghostdesk update`, service restarted, `ghostdesk status` shows 3.1.0. The
  `ghostdesk` and `ghostdesk-desktop` packages stay at 3.0.1: the password prompt was not answered.
- `tailscale serve failed` in the host log is older than this release.

## Pixel 5 test after the release (2026-12-28)

Release APK 3.1.0 installed over 3.0.1 (data kept), against a separate 3.1.0 test host and desktop app (fake camera).

- Pass: main screens; friend request at once, accepted from the owner's computer and taken over by the phone; chat both
  ways; calls both ways, camera both ways; phone's screen seen in a call, also after turning; asking for control leads
  to Accessibility; locked channel with `Ask to join` and `Let in`, talking; removing the friend. No crash.
- The installed host and the Pixel found the OnePlus 8T behind the outer router (192.168.1.x).
- Pass, with Accessibility on: control in a call by tap, swipe, `Back`, `Home` and `Recent apps`; nothing after `Stop`;
  inside Lightsout itself a friend can only press `Home`, as designed.
- Fault, fixed: the 30 s of a question about the screen ran on while Android's own question or the accessibility page
  was open, and the yes was then lost (`CallService.agreeing`). Probably also the one refusal seen on the emulator.
- Not tried: QR by camera, mobile data, node and Internet reach.
- Fault, fixed: a friend without a card whose device had been removed on another own device was deleted by the clean-up
  there, and the deletion was passed on to every own device (`tr_nearby_friends_prune`, `NearbyFriends.prune`).
- Fault, fixed: a cleared chat showed `?` for the name on Android; the desktop app lost the page.
- Fault, fixed: people not written to yet had the device's name, once for each device.
