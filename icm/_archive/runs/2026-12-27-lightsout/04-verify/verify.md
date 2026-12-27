# Verification — Lightsout 3.0.0: people, chats that travel, and a new name

Run slug: `lightsout` · Plan: `icm/_archive/runs/2026-12-27-lightsout/02-plan/master-plan.md`

Release 3.0.0 of Lightsout. The owner approved merging and releasing without trying it by hand.

## Hand test — 2026-12-27

**Set-up.** An isolated network with three devices: "phone" = Android 14 emulator with the minified release app, "computer" = a built headless host
of the same person (`alice`), and a second person's computer (`bob`). Hosts had their own folders. The desktop app ran in Electron, off screen,
against the computer's real host. Sound was a private PipeWire with a tone at Bob; the emulator's microphone gives silence.
All devices started on 2.5.1 (built from tag `v2.5.1`, same signing key) and were then updated.

**The real Pixel 5: not run.** It was locked at the start, in the middle and at the end, so no test copy was installed.
`com.ghostdesk.android` 2.5.1 on it was not touched. The phone results below come from the emulator.

| Story | Result | What was seen |
|---|---|---|
| 5, phone 2.5.1 → 3.0.0 | pass (emulator) | Release APK installed over 2.5.1, same signature, no crash. Account, own computer, friend, code, shared folder, history and an unread message are there; the chat with the own computer is no longer listed. Name is Lightsout |
| 5, computer 2.5.1 → 3.0.0 | pass | A 2.5.1 host made the config; the new host ran on it, with a copy kept aside. Account, pairing, friend, share and chats are there; `chat.before-3/` and `chat/own/` were made. Bob could open the old shares of both devices |
| 5, 3.0.0 with a 2.5.1 friend | pass, with note 1 | Text goes both ways; the composer says "Update the app on bob-pc's device." After Bob's update both old conversations became one |
| 1, away and back | pass (emulator) | Bob off: one tick, "On your computer". Phone in flight mode, Bob on: the computer delivered it. Flight mode off: "Delivered" and Bob's answer were there within about 5 s, without a tap |
| 2, photo and file | pass (emulator) | Photos both ways (sent at 1600 px). 3 MB file with Bob off: "Waiting for bob's device"; Bob on: fetched by itself, same checksum. 2.5 MB file from the phone likewise. "Show" opens Downloads |
| 3, voice message | pass, sound not heard | Recorded, sent and played on both sides. Real microphone and loudspeaker: not run |
| 3, talk live | pass, with note 2 | Ask, let in and off; talk in both directions (state and sound link seen, not heard); ended from each side; no answer ends in "Ended" |
| 4, same chats | pass (emulator) | Same messages on phone and computer; neither shows the other as a contact; read on the computer, the phone's badge went away. A message removed on the computer went from the phone too |
| Desktop app, real host | pass | List, conversation, text, photo, file download, reaction, quote, large emoji, asking for folders and control, live talk with the strip, restart |
| New screens | pass (emulator) | Chats, channels, conversation, attach, photo page, talk strip, folders, settings. No control beyond the screen |

Not run: anything on the real phone, real microphone and speaker, Bluetooth, camera, sharing from another app, clipboard paste and drop,
battery after a night, the look of the new icon in a launcher, installing the `.deb` packages, answering a control request, "Ask to see their screen".

### Found, not changed

1. A friend still on 2.x gets a message **twice**, once from each of the writer's devices, in two conversations, when both are in reach.
   It ends when the friend updates (one message then). Not blocking.
2. Live talk rings on all devices of a person. When one answers, the question stays on the others until it runs out (still there after 8 s;
   answering it does nothing). `accepted` in `gd_walkie.c` and `WalkieService.kt` forget the other invitations but do not close them;
   that needs a new call in the channel layer. Not blocking.
3. Two messages sent within the clock difference of two devices can change places (seen: 134 ms apart, clocks about 0.2 s apart). It follows from `sort` in K5.

No product code was changed.

### Pictures

`dist/shots/hand/` (not in git): `1-*` to `5-*` by story, `d-*` desktop app, `n-*` new screens on the emulator.

## Commands of the hand test

| Command | Result |
|---|---|
| `./gradlew :app:assembleRelease` at `v2.5.1` and here | pass |
| `python3 .blocks/desktop-start.py --out dist/shots/hand/d-block-start.png` | pass: no Node, no network, key hidden |
| `python3 .blocks/phone-shots.py` on the emulator | pass: nothing outside; message bubbles are 38 dp high |
| `python3 -I icm/_tools/links.py` | pass: 0 broken |
| `python3 -I icm/_tools/check_caps.py` | pass: 0 violations |
| `python3 -I icm/_tools/check_icm.py` | pass: 0 violations |

## Commands run (verify stage, 2026-12-27)

| Command | Result |
|---|---|
| TailRTC build and `ctest` | pass: 9/9 |
| Linux full and headless builds with `-DGHOSTDESK_VERSION=3.0.0` | pass, no warning |
| `ctest --test-dir linux/build-full` (all 71, as the release runs it) | 70/71: `test_mdns` fails here. One run also had a single SIGPIPE of `test_portal_pipewire`, not seen again (next full run, 6 direct runs, repeats) |
| `test_mdns` in an isolated network (`11-stack-adapters.md`) | pass |
| `test_mdns` built from `origin/main` sources, run here | the same failure: sources are unchanged; a responder on this network answers. The v2.5.1 Release run on GitHub passed with these sources |
| Full build with `-funsigned-char` (as ARM64), tests with an empty environment | pass, no warning, 70/70 without `test_mdns` |
| Desktop `bun install --frozen-lockfile`, types, test, build | pass: 88 tests |
| Full, headless and desktop `.deb` (amd64), `desktop-deb.py`, OTA web minify | pass |
| Headless CLI links no GUI library | pass |
| `./gradlew :app:testDebugUnitTest :app:lintDebug :app:assembleRelease` | pass; APK signed with the permanent key |
| `node --experimental-default-type=module --test tests/*.test.mjs` | pass: 163/163 |
| `GHOSTDESK_RELEASE_VERSION=3.0.0 node --test tests/site.test.mjs` | pass: 2/2 |
| `site/` in a browser at 360 and 1280 px | no horizontal overflow |
| `python3 -I icm/_tools/links.py`, `check_caps.py`, `check_icm.py --require-clean-specs` | pass after archiving: 0 broken, 0 violations, 0 violations |

Not run: the ARM64 and Android builds on GitHub's runners, Windows (paused), screenshot and end-to-end blocks (owner asks only).

## Context Sync

- [x] Source-root `CONTEXT.md` files, `AGENTS.md`, `icm/_rules/`, `icm/docs/` (slice 19)
- [x] `icm/docs/history.md`, `icm/docs/roadmap-todos.md`, `site/` for 3.0.0 (this stage)
- [x] Run archived to `icm/_archive/runs/2026-12-27-lightsout/` and indexed

## Post-run repo status and audit

- **Repo status:** branch `lightout`; 334 files differ from `origin/main` (+23364 −2893); no key, package or log tracked.
- Findings (from `changes.md` and this stage):
  1. Security, medium: a removed device with changed software can still claim a higher `gen` where nobody heard of the removal (`linux/src/nearby/tr_person.c`, `Person.kt`).
  2. Security, low: the person secret is not wiped in the engine's send queue and JSON parser (`gd_sync.c`).
  3. Behaviour, low: the three faults below the hand test (`roadmap-todos.md`).
  4. Behaviour, low: a phone's friend can be asked again about its computer until the phone shows its new card (`gd_chat.c`, `ChatService.kt`).
  5. Behaviour, low: an offline device of a person with a card also stands under "New chat" (`desktop/src/ui/chat/ChatList.tsx`).
  6. Tests, low: `.blocks/nearby-e2e.py` without a flag fails at "announced without a name" (expects the old name's length).
  7. Performance: battery after a night with `sync` not looked at.

## Decisions made (auto-proceed)

- Release without the owner's hand test, as approved; the real Pixel 5 stays untouched.
- Windows stays paused: no Windows files in 3.0.0.
- The banner `id="next"` is folded into "What's new"; `features.html` states two of the faults as limits.
- Product code was not changed in this stage.

## Rollback

Previous release: **v2.5.1**. Trigger: hosts or phones that do not start after the update, or lost chats or pairings.
Computers: install the v2.5.1 `.deb`; old chats are kept in `chat.before-3/`. Android refuses a lower `versionCode`,
and uninstalling loses app data, so a phone fault is fixed forward with 3.0.1. Keep the `v3.0.0` tag.

## Verdict

pass — no blocking defect. The real phone is still open. The release result is not yet known.

## Release result (2026-12-27)

- v3.0.0 published from `b88c754`; CI and Release green. The first Release run (`2203872`) failed on two racing tests
  (`test_false_cards`, `SyncTest.aRemovalReachesTheThirdDevice`), fixed in the tests only; nothing was published by it.
- This computer's host updated over the air from 2.5.1 to 3.0.0 and runs. `ghostdesk-desktop` stays 2.4.0 until its
  `.deb` is installed with root rights.
- Not run on the real phone (locked). Rollback: see above; Android cannot go back without losing data.

## Audit and test on the real Pixel 5 (2026-12-27, after the release)

The owner asked for it. A minified test copy (`com.ghostdesk.android.debug`) beside the real app, two throwaway hosts on the same network; all removed afterwards.

Against the plan, found and fixed for the next release:

1. Requirement 11: on Android "File" shrank pictures to 1600 px like "Photos". The original goes now (same SHA-256 at the other side).
2. Requirement 12: a picture sent as a file had no small picture, on Android and desktop.
3. Linux: no notification for photos, files and voice messages without words; an `ask` that came by `sync` showed only its word.
4. Requirement 4: the phone asked "wants to chat" about a person it had just written to. Writing to a contact accepts it now, on all own devices.
5. Requirement 16, K7: live talk was turned away as `unpaired` when the calling device was not itself the friend. The contact's own rule decides now.
6. K9: the line of an own voice message had the colour of the bubble, on Android and nearly so on the desktop.
7. A transparent picture turned black on Android when sent as a photo.
8. Tests: `test_bt_services` died of SIGPIPE in 4 of 200 runs; it and `test_portal_pipewire` ignore the signal now, as the host does.

| On the Pixel | Result |
|---|---|
| Sign in, pairing by account, history by itself, own computer not a contact | pass |
| Text, ticks, reaction, photo received, file sent | pass |
| Story 1: written while bob was off, app closed, delivered by the computer, answer and "Read" there on return | pass |
| Voice message with the real microphone | pass: arrived; nobody listened |
| Live talk: asked, accepted, connected | pass after fix 5; no speech sent |

The real app went from 2.5.1 to 3.0.0 on the phone at 08:13 that day, by the owner. Its chats and account after the update were not looked at.

Not run on it: files over 1 MB, camera, Photos picker, sharing from another app, Bluetooth, battery.

## Release result, 3.0.1 (2026-12-27)

- v3.0.1 published from `9b4e355`; CI, Release and Pages green on the first run; the site shows 3.0.1 and the new logo.
- Contents: the audit fixes above and the owner's logo. Before it, three Linux tests that failed on a busy computer were repaired, in the tests only.
- This computer: host updated over the air, `ghostdesk` and `ghostdesk-desktop` packages from 2.4.0 to 3.0.1 (checksums verified); the host answers.
- Not installed on the Pixel by this run. Rollback: install the 3.0.0 packages; Android goes forward only.
