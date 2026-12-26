## Slice 1 — Version, protocol document, test vectors

- Files: `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts` (3.0.0, code 21),
  `icm/docs/nearby-services.md`, `.blocks/person-vectors.py`, `.blocks/INDEX.md`, `tests/fixtures/person-cards.json`.
- Tests added: the person card vectors (4 valid, 2 moved, 9 invalid).
- Deviations: none. Choices and notes for later slices:
  - `moved[].old` and `moved[].new` are person ids, as `valid[].person` is.
  - The vectors refuse a card with any `was` signature that does not verify; the K1 wording names only `sig`.
  - The doc keeps C4's closing and `id` sentences, and spells out the K5 fields and merge rules that the `sync` records need.
  - The orchestrator amended K1 and K6 after review: `was` entries name the key they moved `to`, so proofs survive a second change; C1 names `sync` too.
