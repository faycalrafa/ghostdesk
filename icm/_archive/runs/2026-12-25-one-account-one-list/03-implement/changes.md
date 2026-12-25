## Slice 1 — Linux engine: account and access

Files changed:
- `linux/src/nearby/`: new `tr_nearby_account.{h,c}`, `tr_nearby_auto.c`, `tr_nearby_access.c`, `tr_nearby_wire_access.c`; edited `tr_nearby.{h,c}`, `tr_nearby_{devices,pair,pair_ask,pair_asked,receive,send,tailnet}.c`, `tr_nearby_pair_internal.h`, `tr_nearby_trust.{h,c}`, `tr_nearby_wire.{h,c}`, `tr_nearby_wire_pair.c`
- `linux/src/mdns/tr_mdns_browse.{h,c}`, `linux/src/mdns/tr_mdns.h` (`TR_MDNS_TXT_MAX` 4 to 5, listed on re-planning), `linux/CMakeLists.txt`, `.blocks/pairing-vectors.py`, `tests/fixtures/nearby-pairing.json`

Tests added: `linux/tests/test_nearby_{account,access,auto}.c`; `test_nearby_trust.c` and `test_nearby_pairing_util.c` follow the new device file.

Deviations:
- `test_nearby_auto` sets the username on the listed device directly, not through an announcement.
- `nearby-passkey.json` is still read while the passkey method exists (slice 2 removes it); it is deleted once an account is saved.
- Added helpers the slice does not name: `tr_nearby_trust_block`, `_removed_list`, `_user`, the list parse and write functions in `tr_nearby_account.c`.
- A new account also clears the removed list.

## Slice 2 — Linux host, commands, notifications

Files changed:
- `linux/src/host/`: new `tr_host_grants.{h,c}`, `tr_host_access.c`, `tr_host_nearby_access.c`; edited `tr_host.c`, `tr_host_http.c`, `tr_host_offer.c`, `tr_host_status.c`, `tr_host_internal.h`, `tr_host_nearby{.c,_pair.c,_internal.h}`
- `linux/src/nearby/`: new `tr_nearby_notify_access.c`; edited `tr_nearby_notify{.h,.c,_pair.c}`, `tr_nearby_text.{h,c}`, `tr_nearby_menu.c`, `tr_nearby_pair{.c,_ask.c,_asked.c,_internal.h}`, `tr_nearby.h`, `tr_nearby_srp.{h,c}`, `tr_nearby_trust.{h,c}`, `tr_nearby_wire{.h,_pair.c}`; deleted `tr_nearby_number.{h,c}`
- `linux/src/`: new `cli_account.c`; edited `cli_nearby.{h,c}`, `cli_nearby_pair.c`, `cli_commands.h`, `main.c`
- `linux/CMakeLists.txt`, `.blocks/{nearby-e2e.py,pairing-vectors.py,INDEX.md}`, `tests/fixtures/nearby-pairing.json`

Tests added: `test_host_grants.c`; access cases in `test_peers_auth.c`; `test_host_nearby.c`, `test_nearby_notify.c` and the pairing tests rewritten for the account method; account scenarios in `nearby-e2e.py`.

Deviations:
- Unlisted files with small changes: `tr_nearby_srp.c` (took over the hash), `tr_nearby.h`, `tr_nearby_wire.h`, `tr_nearby_pair_internal.h`, tests `test_nearby_account.c`, `test_nearby_pairing.h`, `test_nearby_pairing_owner.c`, `test_nearby_pairing_util.c`, `test_host_media_wire.c`; new `test_nearby_notify_text.c` (split for the 500-line cap).
- "Disconnecting a stranger forgets their grant" is done from `tr_host_http.c` (`tr_host_access_dismiss`), so `tr_host_sessions.c` is untouched.
- Grants also have `_destroy` and `_forget_stranger`.
- The pairing states "compare" and `number` are gone; the wire parser still reads the two 1.9 methods, only so they can be refused with `hidden`.
- `TR_NEARBY_REMOVED_HINT`, `tr_nearby_easy_passkey` and the failure texts stay, because the panel uses them. Until slice 3 the panel's pairing sheets call routes that now answer 404.
- `nearby-e2e.py --android` is not adapted or run (slice 4); its inner time limit went from 110 s to 240 s.

## Slice 3 — Linux panel: setup, one list

Files changed:
- `linux/src/panel/`: new `tr_panel_rows.{h,c}`, `tr_panel_rows_view.c`, `tr_panel_account{.h,.c,_state.c,_view.c}` (replace `tr_panel_pairing*`); edited `tr_panel_{state.h,state.c,layout.c,render.c,view.h,runtime.c,actions.c,events.c,peers.c,drop.c}`, `tr_panel_nearby{.h,.c}`, `tr_panel_nearby_view.c`
- `linux/CMakeLists.txt`

Tests added: `test_panel_rows.c`; `test_panel_pairing.c` became `test_panel_account.c`; `test_panel_nearby.c` follows the rows.

Deviations:
- Unlisted files with small changes: `tr_panel_peer_actions.{c,h}` (step 3: `launch_peer_url` public), `tr_panel_wayland.c` (renamed include and end call); new block `.blocks/panel-shots.py` (step 6 pictures and a windowless fuzz), `.blocks/INDEX.md`.
- The fuzz ran through the panel's own fuzz step in `panel-shots.py --fuzz` on an ASan/UBSan build (3 seeds of 4000 steps, own network and home), not through `tests/linux/test_linux_panel_smoke_fuzz.py`, which opens windows on the owner's desktop. No headless compositor here.
- Step 6 "dark and light": the panel has one dark palette, so only dark was rendered.
- The request heading is `A nearby device asks for control` (the longer form was cut at 420 px). Where a session line does not fit, size and frame rate are left out.
- `tr_panel_row_t` also has `transfer`. A session without a device from a Tailscale computer that is not listed shares that computer's row. A second session or transfer of one device keeps a row of its own, so it can still be ended.

## Slice 4 — Android engine

Files changed (under `android/app/src/`):
- `main/.../nearby/`: new `NearbyAccount.kt`, `NearbyAuto.kt`, `NearbyAccess.kt`, `NearbyWireAccess.kt`, `NearbyTracker.kt`; edited `NearbyTrust`, `NearbyWire`, `NearbyWirePair`, `NearbyPairer`, `NearbyHub`, `NearbyReceive`, `NearbyDiscovery`, `NearbyTailnet`, `NearbyTransfer`, `NearbyNotifications`, `NearbyPairing`, `NearbyNames`; deleted `NearbyNumber.kt`
- `main/.../data/{Models,MachineRepository}.kt`, `ui/nearby/PairingDialog.kt` (reduced to `PairingFlow.start`), deleted `ui/nearby/PasskeyDialog.kt`
- `.blocks/nearby-e2e.py` (`android_pairing`, `android`)

Tests added: `NearbyAutoTest.kt`, `NearbyAccessTest.kt`; pairing, rules, owner, paired, hub, screens and interop tests rewritten for the account.

Deviations:
- Unlisted files, compile fallout or plan step 2: `NearbyNeeds.kt` (in the background it browses when there is an account; an own pairing runs while the hub runs), `NearbyGuard.kt` (`NearbyPause.forget`/`paused`), `NearbyService.kt` (number actions gone), `AppNav.kt`, `ui/settings/SettingsSheet.kt`, `ui/nearby/PairedDevices.kt` (passkey row gone), `androidTest/.../NearbyDialogTest.kt` (number and passkey dialog tests removed).
- `NearbyTracker.kt` is new, to keep `NearbyHub.kt` under 350 lines.
- The Linux sources of slice 1 were read, as the port needs "the same files, messages and rules".
- The phone's "paired" notification says `It can send files to this phone.`: nobody controls a phone.
- Interop: after a removal the host's own retry is refused and waits a minute, so the host-asks step uses `ghostdesk nearby pair`.
- The request dialog still shows the 1.9 heading, and until slice 5 there is no screen to set the account. `androidTest` compiles but was not run (no phone).

## Slice 5 — Android screens, docs, version

Files changed:
- `android/app/src/main/java/com/ghostdesk/android/`: new `ui/hub/{HubDevices,DeviceCard,HubConnect,HubClipboard,StrangerSheet}.kt`, `ui/account/AccountScreen.kt`; edited `ui/hub/{HubScreen,HubViewModel}.kt`, `AppNav.kt`, `ui/share/ShareTargetDialog.kt`, `ui/nearby/{NearbySection,SafeDialog,PairedDevices}.kt`, `ui/settings/SettingsSheet.kt`, `ui/viewer/{ViewerActivity,ViewerClipboardBridge}.kt`, `nearby/NearbyNames.kt`; deleted `ui/nearby/PairingDialog.kt`
- `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts` (1.10.0, code 13)
- `linux/CONTEXT.md`, `android/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`, `icm/docs/{features,history,roadmap-todos,nearby-sharing-draft}.md`, `site/index.html` (`#next`), `.blocks/INDEX.md`

Tests added: `HubDevicesTest`, `HubConnectTest`, `AccountScreensTest` with `Screens.kt` (emulator); `NearbyDialogTest` and `NearbyPromptTest` follow the new texts.

Deviations:
- Unlisted files: `HubConnect.kt`, `HubClipboard.kt`, `StrangerSheet.kt` (caps), `ViewerClipboardBridge.kt` (an untrusted viewer's `readClipboard`), `NearbyNames.kt` (unused title removed), new block `.blocks/android-shots.py`.
- Screen tests and pictures ran on a throwaway headless emulator, removed afterwards; no phone. 8 tests passed, pictures opened at 360 dp and font 1.5, dark and light. In large type a card drops its icon so that a device code stays on one line.
- A card's `Edit` and `Remove` act on the saved computer only; unpairing stays in `My devices`. An unpaired phone's line is `Files need their OK`.
- Shared text also goes to a paired computer without a saved address, through `connect`.
- `features.md` keeps one catalogue entry; `Nearby pairing` and `Ask to connect` are rewritten or added inside it, so `site-coverage.json` is unchanged.
- `MainActivity` is unchanged: with auto-reconnect on, the viewer can open over the first-start screen, which is there on return.

## 04-verify — fixes from the security review

- `linux/src/nearby/tr_nearby_pair_ask.c`: a pairing that was on its way when the account changed stored the other device in the new account's list. It now stores through `tr_nearby_trust_admit` with the verifier it started with. Test: `test_nearby_auto.c`.
- `linux/src/nearby/tr_nearby_access.c`: a device removed while its permission was being made could keep that permission. It is checked again afterwards and revoked. Test: `test_nearby_access.c`.
- A stranger with the owner's username was listed under `My devices` without a mark until automatic pairing had failed. Marked now: `tr_panel_rows{,_view}.c`, `tr_panel_nearby.c` (requests), `cli_nearby{,_pair}.c`, Android `HubDevices.kt`, `DeviceCard.kt`, `ShareTargetDialog.kt`. Tests: `test_panel_rows.c`, `HubDevicesTest.kt`.
- `icm/docs/features.md`: one sentence for the mark.
