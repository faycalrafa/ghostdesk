# Changes — nearby-pairing

## Slice 1 — Linux pairing arithmetic and storage

- Created `linux/src/nearby/tr_nearby_{srp,number,trust}.{h,c}`, `.blocks/pairing-vectors.py`, `tests/fixtures/nearby-pairing.json`;
  edited `linux/CMakeLists.txt`. Nothing calls the new code yet.
- Tests added: `linux/tests/test_nearby_srp.c`, `linux/tests/test_nearby_trust.c`.
- Group: the prime is OpenSSL's RFC 3526 one. It equals the formula of the RFC computed from pi in Python and OpenSSL's RFC 5054 SRP table;
  N and (N-1)/2 are prime and 5 generates the whole group.
- Fixture for Slice 5: `passkeys[].typed` is the input before NFC, `passkey` after it. Case 2 has a leading zero byte in A, case 3 in S.

Deviations and choices the plan leaves open:

- `.blocks/INDEX.md` gained one line for the new block; the file is not in the slice's table.
- **NFC:** the Linux host has no Unicode library, so it does not normalize. A passkey holding combining marks U+0300–U+036F is refused instead of
  hashed differently from Android. Other text that is not NFC (some non-Latin scripts) is not detected. Slices 3 and 4 should word the refusal.
- Length is 6 to 64 Unicode code points, not bytes or UTF-16 units; Android must count the same way.
- At most 64 paired devices; the next one is refused until one is removed.
- A damaged `nearby.json` now means `nobody` (1.8: visible). `visible` is written true only for `everyone`, so 1.8 never shows more.

## Slice 2 — Linux pairing over the network

- Created `linux/src/nearby/tr_nearby_pair.c`, `tr_nearby_wire_pair.c`; edited `tr_nearby.{h,c}`, `tr_nearby_wire.{h,c}`, `tr_nearby_guard.{h,c}`,
  `tr_nearby_receive.c`, `tr_nearby_send.c`, `tr_nearby_tailnet.c`, `linux/CMakeLists.txt`. The host sets no trust store yet, so it behaves as in 1.8.
- Tests added: `linux/tests/test_nearby_pairing.c` (13 cases; over 500 lines with a cap-exception, as the slice names one file).

For Slice 3 (all in `tr_nearby.h`):

- Config fields `trust` (outlives the instance) and `on_pairing`. `tr_nearby_set_who` stores the choice and follows it; use it instead of `set_visible`.
- `tr_nearby_pair` also fills an error sentence. `tr_nearby_passkey_problem` gives the sentence for a passkey that cannot be used; call it before
  `tr_nearby_trust_set_passkey` too, because only it refuses control characters (`tr_nearby_passkey_valid` of Slice 1 does not).
- An offer from a paired device is reported first as active, never as waiting.
- Local reasons besides the contract: `version` (the other device is 1.8 or older), `cancelled`, `unreachable`, `identity`, `connection`.

For Slice 5, choices the plan leaves open; Android must do the same:

- **Secret tries of the number:** somebody relaying could ask B again and again and reveal only when the number fits. So requests by number that end
  without B's owner deciding also count over all addresses: five in ten minutes pause them for ten (`limit`). A stranger on the network can
  cause that pause; B can still ask by itself.
- **Both ask at once:** the device with the larger id, turned away with `busy`, waits up to 5 s for the other request, which then takes over its
  pairing under the same id. A request never replaces one that already shows a number; then both end with `busy`.
- Whoever has confirmed waits 10 s longer than the 60 s, so that the other side's timeout is always heard.
- Cancelling is told to the other side as `declined`. A full list or a failed save is told as `storage`.
- With `paired`, asking around on Tailscale first uses a throwaway key; only a paired device is then told who asks.

Known limit: with `paired`, the local network announcement (mDNS) still shows this device's name, since paired devices find it that way.

## Slice 3 — Linux routes, commands and notifications

- Created `linux/src/host/tr_host_nearby_pair.c`, `linux/src/cli_nearby_pair.c`, `linux/src/nearby/tr_nearby_notify_pair.c` (split for the line cap);
  edited `tr_host_nearby.c`, `cli_nearby.c`, `tr_nearby_notify.c`, `tr_nearby_text.{h,c}`, `tr_nearby.c`, `tr_nearby_devices.c`.
- Tests: `test_host_nearby.c` (every new route, refused access, wiped bodies), `test_nearby_notify.c` (direct, pairing), `test_nearby_pairing.c`
  (stored names), `.blocks/nearby-e2e.py` (both methods both ways, direct files, removal, `who`, announcement, access, passkey in no file or log).

Open, needs a decision (the fix is in `tr_nearby_pair.c`, which this slice does not list):

- **A paired device that asks to pair again is shown, and then stored, under the name it sends now**, not the stored one. By number the owner sees and
  confirms the new name; by passkey the name changes with only the "is now paired" notice. Instruction 4 is therefore not met for this one case. Using the
  stored name in `pair_open` would close it. Slice 5 must do the same as whatever is decided.

Deviations:

- Files not in the table, needed by the ones that are: `linux/CMakeLists.txt`, `tr_nearby_notify.h`, and the small private headers `cli_nearby.h` and
  `tr_host_nearby_internal.h`.

For Slice 4 and later, choices the plan leaves open:

- `/pair` answers `{"pairing":id}`. `/pair-answer` with `accept` false also cancels a pairing that shows no number yet. `pairing` in GET stays at the
  last one after it ended; compare ids. `tr_nearby_pair_failure_text` words the reasons.
- `/visible` true does nothing while the device is visible already, so it never turns `paired` into `everyone`. `nearby on` and `off` mean `everyone` and `nobody`.
- `ghostdesk nearby accept|refuse <id>` also answers a waiting pairing, which a computer without a desktop needs.
- A passkey is typed twice on a terminal; from a pipe one line is read.
- The menu is refreshed after pairing and removal; its entries do not yet put paired devices first (Slice 4).
- With `paired`, the address record is called `GhostDesk-<8 of the id>.local`, as equal names on two devices could mix up their addresses.
- Known limits: the separate announcement of remote control still carries the computer's name. Requests and parsed values are wiped, but the receive
  buffer of the HTTP server and pieces freed by the JSON parser are not. The one-line summary in `main.c --help` does not name the new commands (Slice 7).

## After slice 3 (main session)

- `tr_nearby_pair.c`, `pair_open`: a paired device that pairs again keeps the name stored first, on both sides. To take a new name it has to be removed
  and paired again. Android must do the same. Test: `test_stored_names`.

## Slice 4 — Linux panel and menu

- New: `linux/src/panel/tr_panel_pairing.{h,c}` (parsing, sheets, requests), `tr_panel_pairing_view.c` (layout and drawing), `tr_panel_typing.{h,c}` (text through
  `libxkbcommon`, loaded at run time, dead keys included). Edited: the panel files of the plan, `tr_panel_actions.c`, `tr_panel_drop.c`, `tr_panel_runtime.c`, `tr_panel_state.c`,
  `tr_nearby.h`, `tr_nearby_devices.c`, `tr_nearby_menu.c`, `linux/CMakeLists.txt`. The subagent stalled twice; the main session finished pictures and tests.
- A device row has `Pair` or `Paired`; the switch became a line that opens `Nearby sharing`: who can reach this computer, passkey, paired devices.
- Security: a request to pair never replaces another one on screen, not even a failed one, as a click meant for the first number would confirm the second
  device. Buttons ignore clicks for 500 ms after a sheet changed by itself. Android must do both.
- A new passkey is typed twice. Passkeys are wiped after sending, on leaving the sheet and when the panel ends.
- `Keep` takes the place of `Remove` when asking, so a double click removes nothing.
- Tests: `test_panel_nearby.c` (pairing, settings, typing with a French layout), `test_nearby_menu.c` (paired first, label).

## Slice 5 — Android arithmetic, storage and protocol

- Created in `nearby/`: `NearbyNumber.kt`, `NearbySrp.kt`, `NearbyTrust.kt`, `NearbyPairing.kt` (state and texts), and split for the line cap `NearbyPairer.kt`
  (the steps), `NearbyWirePair.kt`, `NearbyListener.kt` and `NearbyNeeds.kt` (both moved out of `NearbyHub.kt`).
- Edited: `NearbyWire.kt`, `NearbyReceive.kt`, `NearbyTransfer.kt`, `NearbyHub.kt`, `NearbyGuard.kt`, `NearbyNotifications.kt`, `data/Models.kt`, `data/SettingsRepository.kt`.
- Tests: `NearbyPairingRulesTest.kt` (shared vectors, messages, storage, pause), `NearbyPairingTest.kt`, `NearbyPairedTest.kt` with `NearbyPairingPeers.kt`, `NearbyHubTest.kt`,
  `NearbyInteropTest.kt` and `.blocks/nearby-e2e.py --android` (both methods both ways, direct files, removal, `who`).

Deviations:

- Files not in the table: `NearbyTailnet.kt` (asks as a stranger first, stored names), `NearbyDiscovery.kt` (`NearbyDevice.paired`), `NearbyService.kt` (buttons),
  `SettingsSheet.kt` (the switch sets `who`), `NearbyTestPeer.kt`, `NearbyHubDeviceTest.kt` (the setting's new name; compiled, not run).
- Read besides the listed files: all of slices 3 and 4 in `changes.md`, and `tr_nearby_pair_failure_text`, for the same sentences.

For Slice 6 (all in `NearbyHub`, after `settings()`):

- `pairing`, `pairedDevices`, `hasPasskey`; `pair(device, passkey?)` returns what is wrong or null; `answerPairing(id, match)`, `cancelPairing`, `unpair`, `setPasskey(passkey, done)`,
  whose `done` runs on another thread. `nearbyPasskeyProblem`, `nearbyPairingFailure`, `nearbyPairingFacts` give the texts. `NearbyTransfer.direct`, `NearbyDevice.paired`.
- `pairing` keeps the last one after it ended, and a new request replaces that. The screen must hold on to what it shows and answer by that id (see slice 4), and
  ignore clicks for 500 ms after a change.
- The old switch turns `paired` into `nobody` and then `everyone`; the three choices must replace it. `MainActivity` holds back the automatic connection only for files, not yet for a pairing.

Choices the plan leaves open:

- A damaged `settings.json` now means `nobody` as well, as `who` is in there. Paired devices and the verifier are in `noBackupFilesDir/nearby`.
- Only a pairing that the other device started has a notification and may go on without the screen. Before Android 12 `They match` only opens the app, like `Accept`.
- Known limits: Java's numbers and strings cannot be wiped, and `BigInteger` does not promise constant time. The speed of PBKDF2 was not measured on a phone; the
  other device waits 10 s for it. Nothing of this ran on a phone yet: no adb in this slice.

## Slice 6 — Android screens

- New in `ui/nearby/`: `PairingDialog.kt` (what is shown and when, the number), `PasskeyDialog.kt`, `PairedDevices.kt` (the three choices, passkey, list).
- Edited: `NearbySection.kt`, `ShareTargetDialog.kt`, `SettingsSheet.kt`, `HubViewModel.kt`, `MainActivity.kt` (a running pairing holds back the automatic connection).
- `Pair` or `Paired` beside each device; `Paired` in the share list. The switch became three choices with their meaning, as segments would not fit large type.
- One dialog at a time: a pairing stays until it is closed, also a failed one; other requests wait behind it. Taps are ignored for 700 ms after each change.
  A pairing that succeeds just as its owner cancels it is shown as `Paired`.
- Passkeys: typed twice, only dots, no screenshots, password keyboard with the flag against learning. They are not kept when the screen is made anew.
- Tests: `NearbyScreensTest.kt` (which pairing is shown, when the passkey is offered, saved computers); `NearbyDialogTest.kt` (covered and double taps, typing twice, screenshot and
  keyboard flags, `NearbyTiming` in the log). The device tests compile and were **not run**.

Deviations:

- `AppNav.kt` and `HubScreen.kt`: they connect the screens. A saved computer has no row under `NEARBY`, so its menu offers `Pair for nearby sharing` while it is nearby and not paired.
- `PasskeyDialog.kt` is a file of its own, and the request dialog moved unchanged from `NearbySection.kt` to `SafeDialog.kt`, both for the line cap.
- Codes may take up to three lines instead of being cut in large type.

To look at on the phone: type at 200 %, TalkBack, light and dark. None of it was seen on a screen yet.

## Slice 7 — docs, site and version

- Version 1.9.0 (versionCode 12) in `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts`; `CONTEXT.md` of `linux/`, `android/`, `tests/`; `11-stack-adapters.md`;
  `features.md`, `nearby-sharing-draft.md`, `roadmap-todos.md`, `history.md`; `README.md`; the site's `#next` section with `data-after="1.8.0"`.
- `linux/src/main.c`: only the help line of `nearby`, which now names the new commands. No tests added.
- Deviations: none beyond that line and `README.md`, both asked for by the main session.
- After the hand test: `features.md` ("Tested"), `roadmap-todos.md`, `history.md` and the draft say that nothing was tried between real devices. At release, move `#next` into "What's new".

## Slice 8 — fixes from the security review (2026-12-25)

- **Blocked address:** Android no longer refuses a paired device because of its address (`NearbyReceive.kt`), as on Linux.
- **Latest decision:** `tr_nearby_trust_admit` and `NearbyTrust.addByPasskey` store in one step, only while the passkey is the one that was used. Linux checks who may reach this
  device in that same step and when a pairing takes its place; `tr_nearby_set_who` and `NearbyPairer.cancelUnwelcome` end a pairing of another device that is no longer allowed.
  A pairing that this owner started goes on. A passkey changed meanwhile, also to the same text, is told as `passkey`.
- **Connections:** the oldest one from an unpaired device that has not finished its first message gives way (`claim_conn`, `NearbyGuard.admit`). Three per address stay the limit.
- **Passkey attempts:** strikes for the address; pauses double up to 24 hours, counted from the end of the last one; `on_passkey_pause` and `onPause` tell the owner once.
  A new passkey ends a running pause too. Pairing by number keeps its ten minutes. Easy passkeys are refused only when setting one, as another device may have one from before;
  `0` after `9` counts as part of a run.
- **Shown in the open app and panel:** code, name and `Remove`, which asks once more. What ended before the panel or the app was opened is not shown again.
- **Hint when removing:** panel, app, `ghostdesk nearby unpair`, and a notification after `Remove` in a notification.
- `Too many attempts failed. Try again later.` replaces "in ten minutes", which is no longer always true.
- Split for the line cap: `tr_nearby_pair_ask.c`, `tr_nearby_pair_asked.c`, `tr_nearby_pair_internal.h`, `tr_panel_pairing_state.c`, `NearbyPairTalk.kt`.
- Tests added: `test_nearby_pairing_owner.c`, `test_nearby_pairing_util.c` with `test_nearby_pairing.h`, `test_panel_pairing.c` with `test_panel_nearby.h`, `NearbyOwnerTest.kt`, and cases in the
  existing nearby tests. Each fix was turned off in a copy to see its test fail.

Deviations:

- Files not in the list, each with a small change: `tr_host_nearby.c`, `tr_host_nearby_pair.c`, `tr_host_nearby_internal.h` (the pause, easy passkeys), `tr_nearby_notify.h`, `tr_panel_state.h` (one field),
  `linux/CMakeLists.txt`, `linux/CONTEXT.md`, `NearbySrp.kt` (easy passkeys), `NearbyService.kt` (the button `Remove`), `.blocks/nearby-e2e.py`.
- `nearby-e2e.py` starts a host again before the wrong passkey: with the refusals before it, that is now the third strike.
- `test_limits` expected the ninth silent connection to be turned away; now the oldest gives way.

## After slice 8 (main session)

- `linux/tests/test_peers_auth.c`: uses its own Wake-on-LAN cache. It had added a made-up device to the user's `peer-wol-cache.json`.
- `linux/tests/test_nearby_routes.c`, `test_silent_peers`: closed connections while still counting them, so a fifth peer was rightly asked and the test
  failed now and then. It keeps them open now; 32 runs under load passed.
- `/api/nearby` choices of slice 8 confirmed: a new passkey ends a pause; `1234567890` counts as easy; a pairing that the owner started goes on.

## Second security review (main session, 2026-12-25)

Nothing serious found. The Slice 8 fixes were confirmed on both platforms. Fixed from the low findings:

- `NearbyPairer.kt` `store`: who may reach this phone is read again after storing; an incoming device that the new choice no longer allows is
  removed again (or restored to what was known) and ends with `hidden`. Test `NearbyOwnerTest.aChangeWhileStoringStillCounts`, which fails without the fix.
- `tailhttp.c`, `tailhttp_request.c`, `tr_json.c`: request bodies, the receive buffer and the parser's temporary strings are wiped before they are
  given back, so a passkey sent to `/api/nearby/pair` or `/passkey` leaves no copy on the heap. Clean under ASan/UBSan.

Accepted, recorded in `icm/docs/features.md`: `BigInteger.modPow` on Android is not constant-time (not practical over Wi-Fi at 3072 bits); pairing can be
paused for everyone by many addresses (paired devices and pairings the owner starts are unaffected); a passkey set on Linux with a character that NFC
changes cannot be typed from Android; a pairing can end stored on one side only when the other refuses at the last step.
