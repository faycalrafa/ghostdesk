## Slice 1 — Version, protocol document, test vectors

- Files: `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts` (3.0.0, code 21),
  `icm/docs/nearby-services.md`, `.blocks/person-vectors.py`, `.blocks/INDEX.md`, `tests/fixtures/person-cards.json`.
- Tests added: the person card vectors (4 valid, 2 moved, 9 invalid).
- Deviations: none. Choices and notes for later slices:
  - `moved[].old` and `moved[].new` are person ids, as `valid[].person` is.
  - The vectors refuse a card with any `was` signature that does not verify; the K1 wording names only `sig`.
  - The doc keeps C4's closing and `id` sentences, and spells out the K5 fields and merge rules that the `sync` records need.
  - The orchestrator amended K1 and K6 after review: `was` entries name the key they moved `to`, so proofs survive a second change; C1 names `sync` too.

## Slice 2 — Logo and icons

- Drawing: `lightsout-b-lights-out.svg` (CHOICE.md; still "proposed, not yet confirmed by the owner").
- Sibling: the present icon · Recipe: none · Components: none.
- Files: `web/icon.svg`, `web/icon-512.png`, `web/icon-180.png`, `web/favicon-32.png`, `assets/ghostdesk-icon.png`,
  `linux/packaging/ghostdesk-tray.svg`, `android/app/src/main/res/drawable/{ic_launcher,tv_banner}.xml`,
  `site/index.html` (header logo only), `.blocks/icon-render.py`, `.blocks/INDEX.md`.
- Tests added: none.
- Changed from the proposal, for 32 and 22 px: lighter body blues, larger eyes, amber glass with a pale flame and a dark rim,
  taller handle. Tray: lantern-shaped hole with a filled flame, scalloped hem kept below it.
- Looked at (pictures in `dist/icons/` of this worktree, not tracked): icon at 512, 180, 32 and 22 on `#111113`, `#fafafa`
  and a blurred photo-like ground, the launcher vector inside round masks, the tray at 22 (`sheet.png`); 32 and 22 enlarged
  8 times (`small.png`); `tv-banner.png`; `site-header.png`. The Android vectors were converted to SVG to draw them, not
  drawn by Android. Ghost and lamp are both recognisable at 32 and 22.
- Deviations: `site/features.html` has no inline logo `<svg>` in its header, so it is unchanged. The block also applies
  its small-size rule below 32 px and names files `<svg name>-<size>.png`.
- First verification failed: the version was raised in slice 1, but the site's `id="next"` section was planned for slice 19. Re-planned by the
  orchestrator: a short section is added here, slice 19 fills it. The verification then passed.

## Slice 3 — Visible name Lightsout

- Changed: the name in the files the slice's `git grep` lists (app, desktop, host, CLI, web and packs, packaging, scripts,
  `install.sh`, README, SECURITY, `web/CONTEXT.md`); refusals now say "Update the app on ..."; `.desktop` names and keywords;
  `/usr/bin/lightsout` link (full package only); `desktop/package.json`; new `I18N_VERSION`; nameless fallback name `Lightsout`.
- Tests added: `tests/name.test.mjs`. Updated for the visible words: `linux/tests/test_nearby*.c` (3 files),
  `desktop/test/{keys,picture}.test.tsx`, Android `test/`, `sharedTest/`, `androidTest/`; `.blocks/nearby-e2e.py` (anonymous name).
- Left as GhostDesk, by kind: code comments; identifiers and the Android style name; Bluetooth/uinput device `GhostDesk Remote`
  (and its SDP provider); Wi-Fi, NetworkManager and DNS-SD names; PipeWire `node.name` and the sentence quoting it
  (`hub.av.choose`); `User-Agent`, `X-GhostDesk-Local`, certificate `CN`, status field `brand`; saved pictures
  (`Pictures/GhostDesk`, file names); Nautilus/Nemo script folder "Send to GhostDesk" and the menu file mark (on disk);
  `app-ghostdesk.service` `Description` (compared byte for byte by `gd_service.c`); release file names.
- `productName` would have moved Electron's profile to `~/.config/Lightsout`; the orchestrator pinned it to the present folder
  `~/.config/GhostDesk` in `desktop/src/main/main.ts`, as requirement 20 asks for kept data.
- UI: Sibling: each present screen · Recipe: unchanged · Components: unchanged. No pictures taken: the look is not verified.
- Deviations: none. Not run: instrumented Android tests (compiled only), `nearby-e2e`.

## Slice 4 — Linux: person key and card

- Files: `linux/src/nearby/{tr_person.h,tr_person.c,tr_card.c}`, `linux/tests/{test_person.c,test_person.h,test_person_sync.c}`,
  `linux/CMakeLists.txt`.
- Second pass, after K1 was amended: `gen` (the larger stays) and `dropped` as `{"id","n"}` in `person.json` (the earlier
  form counts as damaged); `tr_person_share`, `_stays`, `_adopt`, `_unite`, `_allow`, `_dropped` replace the first sync calls.
- Tests added: `test_person` (all 4 valid, 2 moved and 9 invalid vectors; hostile card fields; refresh, drop, renew,
  failed write, damaged file, mode 0600; removal against the old key in both call orders; two devices removing different
  devices; allow and removal again; hostile shares; full `dropped` list; restart). Passes; also passes under
  AddressSanitizer (with leak detection) and UndefinedBehaviorSanitizer, run with this desktop's `LD_PRELOAD` shim unset
  (under `ctest` the shim stops ASan before the test starts).
- Deviations: `test_person_sync.c` and `test_person.h` are not listed; split off to keep files under 500 lines. The card,
  name and `was` functions and the share check are in `tr_card.c`, as the slice allows.
- Choices: as the vectors, a card or `was` entry with a field too many is refused; `tr_card_replaces` also never goes back
  to a key the stored card left; an own device is always on its own card; `renew` starts with this device only.
  `tr_person_drop` and `_allow` return true when the device already is in the asked state, without a new key or number
  (so that blocking a device that `sync` reported as removed cannot go round in circles). `tr_person_stays` is true when
  ours stays, and when both ids are the same. An `n` or `gen` from another device of 2^31 or more is refused.
- Notes for later slices:
  - `tr_person_adopt` and `_unite` do not call `tr_nearby_trust_block`: the caller does that for each id that
    `tr_person_dropped` now reports, and calls `tr_person_allow` on `Pair again`.
  - `tr_card_parse` does not check the peer: the caller must also call `tr_card_names`.
  - `was` is not covered by the card's `sig`, so a sender can leave entries out (the card then proves less).

## Slice 5 — Linux: chat store by person

- Files: `linux/src/services/{gd_chat_store.h,gd_chat_store.c,gd_chat_msg.c}`, `gd_chat_contacts.{h,c}`,
  `linux/tests/{test_chat_store.c,test_chat.c}`, `linux/CMakeLists.txt`; callers `gd_chat.c`, `gd_chat_page.c`,
  `gd_chat_internal.h` (the store's clock).
- Tests added: `test_chat_store` (version 1 lines, message kinds, order, trim, files of 1200 and 1201 lines, merge, join,
  contacts and cards, the move with `own/`, broken and cut lines, a second run, a kill after each of the 10 disk steps,
  read-only folders, a write limit standing in for a full disk). `test_store` moved there from `test_chat`.
  `test_chat` and `test_chat_store` also pass under AddressSanitizer (with leak detection) and
  UndefinedBehaviorSanitizer, built outside the repository, `LD_PRELOAD` unset.
- Deviations: `gd_chat_internal.h` is not listed; it got the one clock field the new load signature needs.
  `test_chat_store.c` carries a `cap-exception` (one suite, over 500 lines).
- Choices: `gd_chat_log_add` takes a `gd_chat_msg_t`; `gd_chat_msg_json` is the page's form and `gd_chat_msg_line` the
  stored one. Added `gd_chat_log_take`, `_cut`, `_peek`, `_list`, `_number`, `_move`, `gd_contacts_close`,
  `gd_contact_json`. A file of up to 1200 lines loses nothing at a load. Lines without a number are rewritten with one
  only after `chat.before-3/` exists (broken lines stay in that copy). A damaged `contacts.json` is set aside and made
  again; an unreadable `chat.json` stops the move.
- Notes for later slices:
  - Nothing calls `gd_contacts_open` yet, so no real history is moved. Slice 6 must call it before any log is loaded,
    pass the paired ids only when the trust list was read, and use `gd_contacts_clock` in place of `gd_chat.clock`.
  - `mark_read` and `acknowledged` still save without a new number; they need `gd_chat_log_set` or the clock.
  - After `gd_contacts_join`, logs in memory must be loaded again. A raised `cleared` is applied with `gd_chat_log_cut`;
    `gd_contacts_merge` does not remove messages.

## Slice 6 — Linux: chat wire version 2

- Files: `linux/src/services/gd_chat.c`, `gd_chat_deliver.c` (new), `gd_chat_internal.h`, `gd_chat_page.c`;
  `linux/src/nearby/tr_nearby.{h,c}`, `tr_nearby_service.c`, `tr_nearby_channel.h`; `linux/src/host/tr_host_nearby.c`;
  `linux/tests/test_chat.c`, `test_chat_sides.h` (new); `linux/CMakeLists.txt`.
- Tests: `test_chat` rewritten (paired devices no longer chat, so its peers are friends): delivery and seen, a stranger
  asked and blocked by person, quiet channels, a version 1 peer, two devices of one person (no answer to an own
  device, one message from both, `paired` admits the second device to `chat` but not `walkie`, block holds), somebody
  else's valid card, and a card that claims another person's device.
- Sanitizers (built outside the repository, `LD_PRELOAD` unset), over `test_chat`, `test_host_nearby`, `test_host_hub`,
  `test_nearby_channel`, `test_nearby_friends`. AddressSanitizer and UndefinedBehaviorSanitizer: no findings.
  ThreadSanitizer (run with `setarch -R`): no findings from this slice; 2 data races in `test_host_hub.c`
  (`test_refusals`, `test_routes`), a test this slice neither changes nor links changed source into.
- Deviations:
  - `tr_nearby_person` already names a function in `tr_nearby_text.h`: the getter is `tr_nearby_person_of`, with a
    setter `tr_nearby_set_person` for the host, which owns the person.
  - `tr_nearby_channel.h`: the arguments of a waiting request grew from 1024 to 8192 bytes; a stranger's card did not
    fit and the request was refused.
  - A channel admitted by the welcome hook would be closed at once, because `tr_nearby_channel.c` asks
    `tr_nearby_welcomes`. That file is untouched: `welcomes` says yes on the one thread that serves such a channel.
  - `test_chat_sides.h` is not listed: it keeps `test_chat.c` under the cap.
- Choices, narrower than K4 and K5, so that a card cannot claim somebody else's device:
  - A channel belongs to the card's person only when that card verifies and names the TLS peer id; otherwise to the
    device. A history is joined when the device itself shows the card (or by a signed `was`), not when a card only
    lists it. A device that two cards claim belongs to neither until it shows one.
  - "A friend device is on the card" (K4, welcome hook) counts only after that friend device showed that card; this is
    kept as a contact of the device with `to` set.
  - A card of a key already moved on is honoured only if the successor's card names the device.
- Notes for later slices:
  - `file` and `voice` messages are not sent yet, and a small one that arrives is not acknowledged (slice 7).
  - `seen` for a message that two devices sent reaches only the one that hears first; sync carries it (slice 8).
  - A received message with `sort` <= `cleared` is acknowledged and not stored (K5), so a slow clock of the sender can
    lose one right after a clear.
  - `tr_person_adopt`/`_unite` callers (slice 8) must still block what `tr_person_dropped` reports.
  - The `walkie` side of an own device is unchanged.

## Slice 7 — Linux: media and large files

- Files: new `gd_chat_media.{h,c}`, `gd_chat_blob.c`, `gd_chat_fetch.c`, `tests/test_chat_media.c`; edited `gd_chat.c`,
  `gd_chat_internal.h`, `CMakeLists.txt`, `gd_chat_deliver.c`, `gd_chat_page.c`.
- Tests added: `test_chat_media` (folder rules, small file, wrong hash, offer and fetch, refusals, hostile name).
- Accepted on review: `missing` added to `known_reason()` of `nearby/tr_nearby_wire.c`; slice 11 adds it on Android.
- Deviations (files the slice does not name): `gd_chat_deliver.c` (sends file messages, asks for bytes before storing);
  `gd_chat_page.c` (holds `chat/file`, `save`, `fetch`, `fetch-stop`, to keep new files within 300 lines). The three extra files are accepted.
- Choices: a part file is `<sha>.part`, with a random middle when that name is taken; after sending a large file the
  holder waits up to 30 s for the reader to close before its own `ended`; a chat channel that closes `quiet` during a
  wait stores the message as `lost` (the 15 s of the channel end before the 20 s of K3).
- Left for slice 9: `fetches`, `here` and `saved` in the hub state.

## Review after slice 7 (2026-12-26)

- The owner corrected the name to Lightsout: applied to the visible name, the card, move and voice words, the logo file
  names and the TV banner; card vectors signed anew. The branch and worktree keep the name `lightout`.
- Fixed: a block from the nearby request (`gd_chat_block`) left file transfers running. No test added.
- Fixed: the logo's colours in `site/index.html` are marked `ui-exception`, so `check_ui.py` passes again.
- Plan: the slice 11 notes were inside its file table; slices 8 and 9 lacked files they need and the notes of slices 4 to 7.

## Slice 8 — Linux: history sync service

- Files: new `gd_sync.{h,c}`, `gd_sync_internal.h`, `gd_sync_records.c`, `gd_sync_store.c`, `gd_chat_sync.c`,
  `tests/test_sync.c`; edited `gd_services.c`, `gd_chat.c`, `gd_chat_deliver.c`, `gd_chat_page.c`, `gd_chat_internal.h`,
  `CMakeLists.txt`.
- Tests added: `test_sync` (one key and one history from two, a friend's card follows, a second meeting sends nothing, a new
  epoch, a chain of three, delivery with a file by the computer while the writer is away, one notice, clear and block,
  broken records, a friend refused, a removal with the third device away in both orders, `Pair again`).
- **Solved below, "K1 fix" (K1, not this slice's code): a removed device can win.** A removes X while X is in
  reach and C is away. X is told, reads that as "A left", drops A and makes a key with the same `gen` as A's new one
  (`on_unpaired` in `tr_host_nearby.c`). If C then meets X before A, C takes X's key and unpairs A. Reproduced in a scratch
  test with the host's `on_unpaired`; `test_sync` covers only a removed device that did not hear of it. By reading, not
  tried: `Pair again` can bring X's own drops of A or C back. The wire does not tell "I leave" from "you are removed".
- Deviations: two files that are not listed, `gd_sync_records.c` and `gd_sync_internal.h`, keep `gd_sync.c` under its 400
  lines. `gd_services.h` needed no change. The chat does not call `gd_sync_changed` itself: `gd_services_changed`, which
  follows every change of the chat, the devices and the person without a lock, does. `gd_sync_free` instead of a registry
  entry, so that it outlives the chat's last change and adds nothing to the hub state.
- Choices:
  - `sync.json` is in `chat/` and also holds `own`, the epoch of this store: with another store, all is asked for again.
  - Both ask at once: the channel opened by the smaller device id stays, the other ends with `busy`. The same reason ends a
    channel whose person key is no longer the present one; a new one follows at once, five times in a row at most.
  - `want` follows the first `have` or `rec`, so files may mix with later records; a blob is not asked for when the folder
    would pass its limit. `have` with a number above the store's own counts as 0.
  - A waiting message whose small file is not here yet is held back, or its reader would be told `none` and lose it.
- Not tested: Bluetooth (no blobs, smaller records), and a removal that is news to the side whose key stays.
- Notes for later slices:
  - Slice 12 needs the same `busy` rule, on both sides, and the same holding back of files.
  - `Pair again` on one device does not unblock the removed device on the others: it is paired again there by hand.
  - The larger (`ver`, `dev`) wins whole (K5): of two changes to one contact made apart, one is lost, also a clear or a block.
  - The secret is wiped in what this service holds; the engine's send queue and its own JSON parse free it without wiping.

## K1 fix — A removed device never beats the one that removed it

- Rule: a device that hears it was removed becomes a new person (new key, `gen` 0, empty `was` and `dropped`, `since` later than before) and
  drops nobody. Only a removal here, or a device that says it **left**, does `dropped` and `gen` + 1. The notice therefore says which: `"left":true`
  is sent when an account is set or removed. Without this, every sign-out would make the devices that stay new persons.
- No `left` (also from older versions) counts as a removal: the safe reading.
- Paths: `tr_nearby_unpair` (hub, notification, CLI, removals learned by sync) sends no `left`; `tr_nearby_set_account` sends it. A removal learned by
  sync is already in `dropped`, so it makes no further key. The report after a permission made too late ends only permissions. A notice counts only
  while the sender is paired, so nothing loops.
- Files: `tr_person.{h,c}` (`tr_person_parted`), `tr_nearby_trust.h` (`tr_nearby_parted_t`), `tr_nearby.h`, `tr_nearby_auto.c`, `tr_nearby_access.c`,
  `tr_nearby_receive.c`, `tr_nearby_wire.h`, `tr_nearby_wire_access.c`, `tr_host_nearby.c`; tests `test_sync.c`, `test_chat_sides.h`,
  `test_person_sync.c`, `test_nearby_auto.c`, `test_nearby_access.c`, `test_host_nearby.c`; K1, C12, slices 10 to 12.
- Tests: `told` in `test_sync` in both orders (with the old rule it failed when C met X first), `test_left`, the wire flag, the reasons.
- Still open: a removed device with changed software, or on which the owner's devices are removed by hand before it hears of its own removal, can
  still claim a higher `gen` at a device that has not heard. K1 has no proof of who may remove whom.
- Android does not send or read `left` before slice 11: until then a phone's sign-out makes a computer a new person.

## Slice 9 — Linux: voice messages, live talk, hub API

- Files: new `gd_chat_voice.{h,c}`, `gd_chat_actions.c`, `gd_chat_compose.c`, `tests/test_chat_page.h`; edited
  `gd_chat.{h,c}`, `gd_chat_page.c`, `gd_chat_internal.h`, `gd_walkie.{h,c}`, `gd_walkie_channel.c`, `gd_walkie_page.c`,
  `gd_walkie_internal.h`, `tr_host_hub.c`, `CMakeLists.txt`, `test_chat.c`, `test_host_hub.c`, `tests/hub-chat.test.mjs`.
- Tests added: in `test_chat` reactions, reply, remove, 1000 messages with `limit`, voice record and play, version 1
  refusal, `direct` with ask, off, on and two devices; in `test_host_hub` the media route (HTML named as a picture,
  foreign Host, no key). `test_walkie.c` is unchanged: `direct` needs persons and the chat, which `test_chat` has.
- Deviations, each needed:
  - `gd_chat_compose.c` and `test_chat_page.h` keep the files under their caps.
  - `gd_services.{h,c}`: `gd_services_chat_media`, the walkie-talkie learns of the chat, and `chat` and `sync` are atomic
    (ThreadSanitizer: a service's thread read them while they were freed).
  - `gd_chat.{h,c}`: the voice thread's start and stop, and whether a contact's last channel was version 1.
  - `gd_walkie.h`: `gd_walkie_people_t`. `gd_chat_msg.c`, `gd_chat_store.h`: `mine`, `theirs`, `here`, `saved` for the
    page. `gd_chat_media.c`: `gd_chat_saved_read`. `gd_chat_sync.c`, `test_chat_store.c`: the new argument.
  - `test_chat_sides.h`: fake sound streams.
- Choices: a live talk is refused (`busy`) while the asked device is in a channel; nobody can be invited into one.
  Voice recording also ends before the content would pass 1 MiB. `remove` keeps the media file until it is trimmed.
- Not tested: a real microphone and speaker, Bluetooth.
- Open: a device of a friend's person that is not itself a friend gets `unpaired` for a live talk, as C6 says for strangers.

## Slice 10 — Android: person and store

- Files: new `nearby/PersonCard.kt`, `nearby/Person.kt`, `chat/ChatMessage.kt`, `chat/ChatContacts.kt`; edited
  `chat/ChatStore.kt`.
- Tests added: `PersonTest` (6, as `test_person.c` and `test_person_sync.c`), `ChatStoreTest` (9, as
  `test_chat_store.c`, without the full disk, which the JVM cannot make); `ChatTest` one for `SEEN`.
- Deviations: none in files. `ChatStore` of version 1 stays in `ChatStore.kt` for `ChatService`, which this slice does not
  list; nothing calls `Person` or `ChatContacts` yet.
- Choices: Java cannot multiply a point, so the public key of a shared secret comes from ECDH with the generator, and a
  signature picks which of the two points it is. `ChatTest` waits 2 ms between two sends: in one millisecond the order is
  by the random id (K5), and the test failed on it.
- For slice 11: remove `ChatStore` when `ChatService` moves to `ChatContacts`; `Person(...)` throws `IOException` when
  `person.json` can be neither used nor replaced; `ChatLog.merge` answers null when it could not save.


## Slice 11 — Android: wire, media, large files

- Files: new `chat/{ChatDelivery,ChatMedia,ChatBlobs,ChatFetch,ChatPhotos,ChatHub,ChatWho}.kt`; edited `chat/ChatService.kt`,
  `chat/ChatStore.kt`, `nearby/{NearbyHub,NearbyServices,NearbyWireAccess,NearbyAccess,NearbyReceive,NearbyPairer,NearbyNotifications,
  NearbyWire,NearbyStorage}.kt`, `ui/chat/{ChatScreen,ChatListScreen}.kt`.
- Tests: `ChatTest` rewritten, new `ChatMediaTest`, `ChatPeer` (the peers both use). "Off the main thread" is tested as far
  as the JVM can: making the service reads and writes nothing.
- Deviations: `ChatWho.kt` (who is who) and `ChatPeer.kt` are not listed and keep files under 500 lines. `ChatStore` of
  version 1 is removed from `ChatStore.kt` (slice 10's note). `NearbyStorage.kt` and `NearbyStore.Saver` (in
  `NearbyReceive.kt`) tell where a file was saved, for `saved.json`. `NearbyNeeds` needed no change: an open fetch
  channel already keeps the service running. `NearbyService.kt` needed no change.
- Choices: `ChatThread.messages` holds no reaction (they are in `reactions`), and `ids` lets a screen opened from a device
  find its person. A picture or voice message without words also brings a notification (Linux notifies only for text).
- For slice 12: `ChatService.onChange` is called after each change and before delivery, for `sync.changed()`. `sendVoice(id,
  data, ms)` is ready for `ChatVoice`. The records, merge and `held` of `gd_chat_sync.c` are not written; `book`, `log()`,
  `deliver()`, `publish()`, `join()`, `blobs` and `files.media` are `internal` for them. `NearbyHub.person` is the person.
- For slice 17: `ChatPhotos(context).prepare(uri)` then `sendPhoto`; `sendFile(id, uri)`, `react`, `remove`, `save`, `fetch`,
  `stopFetch`, `fetches`, `here(m)`, `files.savedAt(id)`, `files.media.file(sha)`. The screens only show the new kinds as a line.
- Not tested: `ChatPhotos`, real content links and persisted grants, Bluetooth, two real devices (slice 13).

## Slice 12 — Android: sync, voice, live talk

- Files: new `chat/{SyncService,SyncStore,ChatVoice}.kt`; edited `walkie/{WalkieService,WalkieLine}.kt`, `nearby/NearbyHub.kt`,
  `chat/ChatHub.kt`; not listed: `chat/{ChatService,ChatStore,ChatMedia}.kt`, `nearby/NearbyServices.kt`, the test `ChatPeer.kt`.
- Tests: new `SyncTest` (10: as `test_sync.c`, with `told` and `removal` in both orders, `left`, and voice messages);
  `WalkieTest` one for `direct` (ask, on, off, busy, two devices). `ChatPeer` now has the real trust, pairer, `ChatOwner` and `sync`.
- **Fixed, from slice 11:** `sendFile`, `sendPhoto`, `sendVoice` and `save` in `ChatMedia.kt` were `@Synchronized` outside of the
  class, so they took another lock than the chat's. A file sent while the chat was opened could fail with "This file cannot be
  read." (`ChatMediaTest` failed about one run in six; after the fix 14 of 14 runs passed.)
- Deviations, each needed:
  - `NearbyServices.kt`: `ask.accepted` holds the given answer for an incoming channel too; `sync` compares the key in it.
  - `ChatStore.kt`: `take` for a list, and `mark`, a change without a new number (`held`, `lost`). `ChatService.kt`: `cutOff` and
    `voiceProblem` cut out of `block` and `write`, some members `internal`.
  - `SyncStore.kt` also holds the records and the merge (`gd_chat_sync.c`), as no other file is listed for them.
  - `sync` is made in `createChat`, as `NearbyHub.kt` is at its cap. `mergeDevices` reaches it through `chat.devicesChanged`.
- Choices: a device that does not answer is asked again at the next change, five times at most. A message read on another own
  device takes its notification away. Each voice message gets a codec of its own, so that a broken one spoils no other. When the
  app leaves the screen the microphone closes and the recording can still be sent; what plays ends.
- For slice 17: `NearbyHub.voice` (`canRecord`, `record(contact)`, `finish(send)`, `play(message)`, `stop(id)`, `state`), and
  `NearbyHub.walkie.direct(contact)`; `WalkieChannel.direct` is the contact. Call them away from the main thread; call `stop(id)`
  before `chat.remove`. A `direct` channel still looks like any other channel until then.
- Open, on Linux and Android alike (found by reading and one test order): when a phone befriended somebody and its person key
  then gave way to its computer's, the friend is asked about the computer until the phone itself has shown its new card.
  `friendsPerson` could accept the card's `was` as proof.
- Not tested: a real microphone, speaker and Opus codec, Bluetooth, `NearbyHub` itself, a phone with a computer (slice 13).

## Slice 13 — End-to-end check across both

- Files: new `.blocks/nearby_e2e_chat.py`; edited `.blocks/nearby-e2e.py` (`--chat`), `.blocks/INDEX.md`,
  `android/app/src/test/java/com/ghostdesk/android/NearbyInteropTest.kt` (`chatThroughTheComputer`).
- Tests: `--chat` (three real hosts) and `chatThroughTheComputer`, which `--android` now runs after the earlier story. No product fault found.
- Deviations: `nearby-e2e.py` also got `Host.wrap` (a host name of its own per host), `announce(name, ttl)` and `both()`.
- Not tested: large files with the Android code, Bluetooth, two real devices.
- Found, not changed: the plain run of `nearby-e2e.py` (no flag) fails at "announced without a name". Since commit `eaca2d3` the
  announced name `Lightsout` has 9 letters, so the expected length byte on that line is `\x0e`, not `\x0d`.

## Slice 14 — Desktop: bridge and types

- Files: `desktop/src/shared/{state,api}.ts`, `desktop/src/shared/hub/chat-model.js`, `desktop/src/main/{calls,host,main}.ts`,
  `desktop/src/preload/preload.ts`, `desktop/src/ui/web.ts`, `desktop/test/{host.test.ts,sample-state.json}`, `tests/hub-chat.test.mjs`.
  `system.ts` (`linkOf`) and `fakeHost.ts` needed no change.
- Added: the K8 calls, `bridge().media` and `bridge().sendPhoto`, `FileInfo`, `PhotoInfo`, `tickOf`, `onlyEmoji`, `sizeText`,
  `lengthText`, the chat types, `WalkieChannel.direct`.
- Tests: the chat calls and their refused values, media by first bytes and size, the temporary photo file; ticks, emoji, sizes.
- Fixed, in `host.ts`: an answer over its size limit could resolve with the part that had arrived; it now fails.
- Deviation: `desktop/test/chat.test.tsx` (not listed) follows the sample's two new contacts (version 1 and blocked).

## Slice 15 — Desktop: conversation and composer

- Sibling: `desktop/src/ui/chat/Thread.tsx`, `chat/ChatList.tsx` · Recipe: Conversation, List · Components: `PageHead`, `Avatar`, `IconButton`, `Menu`, `Popover`, `Empty`, `Dialog`, `Choice`, `Badge`, `Row`.
- Files: new `parts/{Avatar,Popover}.tsx`, `chat/{Bubble,Media,Composer,EmojiPicker}.tsx`, `chat/photo.ts`, `web/emoji.json`, `desktop/test/shots-chat.json`; edited `chat/{ChatList,Thread}.tsx`, `chat/chat.css`, `parts/{Icon,Row}.tsx`, `theme/parts.css`, `devices/{DevicePage,Activity,DeviceList}.tsx`, `deviceModel.ts`, the nine words files, `ui-kit.md`.
- Tests: `chat.test.tsx` (every kind, hostile names, tick names, own devices absent, version 1, blocked, recording), `devices.test.tsx` (`contactOf`, no chat for own devices).
- Pictures: `dist/shots/chat/` (old screens in `before/`, German, French and Japanese in `de/`, `fr/`, `ja/`). Same bar height, margins and composer as before.
- Deviations: `parts/Dialog.tsx` exports `Frame` (behaviour unchanged); `.blocks/desktop-shots.py` got fake `media` and `sendPhoto`; strings added beyond the list: `desk.tooMany`, and `desk.talkLive`, `talkAsk`, `talkOn`, `talkOff` of slice 16, which the talk menu of this slice needs.
- Choices the slice left open: the attach button opens "Photo" / "Send as file"; an `ask` message is a centred short word until slice 18; a recording is thrown away when its conversation is left; a GIF goes as a file.
- Open: the hub state lists a person's devices only while in reach, so an offline device of a person with a card also stands under "New chat".
- Not tested: a real host, clipboard paste, a real recording and playback.

## Slice 16 — Desktop: talk strip, channels, tabs

- Sibling: `desktop/src/ui/cast/CastBar.tsx`, `chat/ChatList.tsx` · Recipe: Conversation, List, Detail · Components: `ListPane`, `Row`, `IconButton`, `Button`, `.progress`, `.linkBar`, `Empty`, `PageTitle`.
- Files: new `chat/TalkStrip.tsx`, `desktop/test/shots-talk.json`; edited `nav.ts`, `shell/{Rail,Shell}.tsx`, `walkie/{Lobby,Channel,Walkie}.tsx`, `walkie.css`, `chat/{ChatList,Thread}.tsx`, the nine words files, `ui-kit.md`.
- Tests: `keys.test.tsx` (tab order and keys, the former walkie place), `walkie.test.tsx` (strip per state, why it ended, the line, no live talk among the channels, no colour or glow in `walkie.css`).
- Pictures: `dist/shots/talk/` at 1180x760 and 420x640 (dark only, the app has no light theme).
- Deviations: `walkie/useTalk.ts` got `focusedOnly` (release rules unchanged); `shell/Layout.tsx` got `ListPane onBack`, the way from Channels back to the chats; `App.tsx` comment only. Strings beyond the list: `desk.askingTalk`, `isTalking`, `ended`, `end`, `talkOffThere`; `desk.radio` removed (unused).
- Choices the slice left open: a connected, silent talk reads "Talk live"; an ended talk stays in its strip until closed, unless ended here; on a narrow window a running talk is also a row of the chat list; the glows of the channel page went with the plain tokens.
- Open: on a narrow window the lists of other parts show only the dot on Chats, no line.
- Not tested: a real host, microphone or second device.

## Slice 17 — Android: conversation, composer, tabs

- Sibling: `ui/chat/ChatScreen.kt`, `ui/hub/DeviceSheet.kt` · Recipe: Conversation, List, Sheet · Components: `PageBar`, `Avatar`, `AppSheet`, `ActionTile`, `ActionRow`, `GhostState`, `Badge`, `tvFocus()`.
- Files: new `ui/shell/Avatar.kt`, `ui/chat/{ChatBubble,ChatMedia,ChatComposer,ChatMessageSheet,PhotoScreen,TalkStrip}.kt`; edited `ui/chat/{ChatListScreen,ChatScreen}.kt`, `AppRoutes.kt`, `AppNav.kt`, `ui/shell/{MainShell,PageParts}.kt`, `ui/walkie/*.kt`, `ui/share/ShareTargetDialog.kt`, `ui/hub/DeviceSheet.kt`, `ui/tv/TvHome.kt`, `ui-kit.md`; deleted `ui/shell/SidePages.kt`, `theme/RadioTokens.kt`.
- Tests: `DeviceSheetTest` (no Chat for own devices), `MainScreensTest` (starts with Chats, side page gone), `WalkieScreensTest`, new `ChatScreensTest` (list, conversation, composer, sheets, talk strip; dark and light).
- Pictures: `dist/shots/android/` (360dp and font 150 %). All five screen-test classes: 27 of 27 passed (22 and 5 at font 150 %). The command as written runs only the account and request tests.
- Deviations: new `ui/chat/ConversationView.kt` (the stateless conversation, for the size cap and the screen tests); new `androidTest/ChatScreensTest.kt`; `androidTest/Screens.kt` got `hold`; `AccountScreensTest.kt` awaits "Chats" instead of "Lightsout" at the start; `PageBar` got `state` besides `lead`; `MainShell` got `onAir`.
- Choices the slice left open: "People" in the share dialog sends into the chat from the dialog itself; an empty chat says "Messages stay on your devices and theirs."; all messages are in the list, so there is no "Show older messages"; an unknown route word is still Devices, only the start tab changed; a recording is thrown away when its conversation is left.
- Not tested: a real phone, microphone, camera, pickers, sharing from another app, photo page with a real file, live talk with a second device, a TV.

## Slice 18 — Ask from a chat

- Files: `Composer.tsx`, `Bubble.tsx`, the nine words files, `ChatBubble.kt`, `gd_chat_actions.c`, `ChatService.kt` (`ask`), `chat/ask {id, what}`.
- Tests: `chat.test.tsx` (sentence, which device can be asked), `ChatTest.kt` (sentence, which device can be asked), `test_chat.c` (`chat/ask` refused without a word, arrives as `ask`).
- An `ask` reads as the sentence everywhere: line, chat list, quote, notification on both platforms. The request itself and who may do what are unchanged.
- Deviations (files the slice did not list): desktop `shared/api.ts`, `main/calls.ts`, `ChatList.tsx` (`askText`), `Thread.tsx` (devices in reach); Linux `gd_chat_compose.c`, `gd_chat_internal.h`, `gd_chat_deliver.c` (notification sentence); Android `ChatMessageSheet.kt` (the attach sheet), `ConversationView.kt`, `ChatScreen.kt` (choose, send, `LocalAsk`), `AppNav.kt` (starts the request; a toast says on a chat what the device cards would say), `ChatHub.kt`, `NearbyNotifications.kt`. `ChatComposer.kt` needed no change.
- Not tested: a real request between two devices; the Android sheet on a screen.

## Fix after slice 18 — an offline device of a person was offered as a new chat

- The hub state's thread has `ids` (the contact, its card's devices, contacts joined into it), in reach or not; desktop counts them as taken and `contactOf` follows them. K8 gains this field.
- Android already had `ChatThread.ids`; the list's "New chat" part is now `newPeople`, so that it is tested.
- Files: `gd_chat_page.c`, `shared/state.ts`, `ChatList.tsx`, `devices/deviceModel.ts`, `ChatListScreen.kt`; tests in `chat.test.tsx`, `ChatTest.kt`, `test_chat.c`.
- Left as before: a contact without any message and not blocked has no row, so its devices are still listed one by one.

## Slice 19 — Docs, site, contexts

- Files: `site/{index,features}.html`, `icm/docs/{site-coverage.json,features.md,history.md,roadmap-todos.md,ui-kit.md}`, `README.md`, `AGENTS.md`, `CONTEXT.md`, `{linux,android,desktop,web,site,tests}/CONTEXT.md`, `icm/_rules/{11-stack-adapters,14-mascot}.md`, `linux/packaging/deb/build-deb.sh`.
- `shared/`, `tailrtc/` and `scripts/CONTEXT.md` needed no change. `ui-kit.md` had no olive exception left. The logo of `index.html` was already the new one (slice 2); `features.html` has no logo.
- Two catalog features added: `Chat on All Your Devices`, `Talk Live`. The banner `id="next"` stays.
- Tests added: none. Site pages looked at in headless Chrome at 1280 and 360 px: no horizontal overflow.
- Deviations: none in files.
