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
