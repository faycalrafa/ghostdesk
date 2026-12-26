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

- Drawing: `lightout-b-lights-out.svg` (CHOICE.md; still "proposed, not yet confirmed by the owner").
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

## Slice 3 — Visible name Lightout

- Changed: the name in the files the slice's `git grep` lists (app, desktop, host, CLI, web and packs, packaging, scripts,
  `install.sh`, README, SECURITY, `web/CONTEXT.md`); refusals now say "Update the app on ..."; `.desktop` names and keywords;
  `/usr/bin/lightout` link (full package only); `desktop/package.json`; new `I18N_VERSION`; nameless fallback name `Lightout`.
- Tests added: `tests/name.test.mjs`. Updated for the visible words: `linux/tests/test_nearby*.c` (3 files),
  `desktop/test/{keys,picture}.test.tsx`, Android `test/`, `sharedTest/`, `androidTest/`; `.blocks/nearby-e2e.py` (anonymous name).
- Left as GhostDesk, by kind: code comments; identifiers and the Android style name; Bluetooth/uinput device `GhostDesk Remote`
  (and its SDP provider); Wi-Fi, NetworkManager and DNS-SD names; PipeWire `node.name` and the sentence quoting it
  (`hub.av.choose`); `User-Agent`, `X-GhostDesk-Local`, certificate `CN`, status field `brand`; saved pictures
  (`Pictures/GhostDesk`, file names); Nautilus/Nemo script folder "Send to GhostDesk" and the menu file mark (on disk);
  `app-ghostdesk.service` `Description` (compared byte for byte by `gd_service.c`); release file names.
- `productName` would have moved Electron's profile to `~/.config/Lightout`; the orchestrator pinned it to the present folder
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
