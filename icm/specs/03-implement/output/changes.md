# Changes — 2.2.0 casting and Android TV

## Slice 1 — Version 2.2.0 and Linux file picker

- Files: `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts`, `linux/src/services/gd_cast_page.c`,
  `gd_cast_internal.h`, `gd_cast.c`.
- Tests: none listed.
- Deviations: none.

## Slice 2 — Hub cast page and bar

- Files: `web/hub/{cast-model.js,cast.js,hub.js,index.html,hub.css}`, `web/i18n.js`, `web/i18n/*.json`,
  `tests/hub-cast.test.mjs`.
- Tests: `tests/hub-cast.test.mjs` (written, tests deferred to slice 17).
- Deviations: extra strings `hub.cast.state.{opening,waiting,loading,playing,paused,ended,lost}` so receiver states
  are translated; `hub.service.cast` already existed and was left as is. The slice's `node --check a b c` cannot pass
  on ES modules (checks one file, as CommonJS); ran `node --experimental-default-type=module --check` on each file.
  `cast.js` is 285 lines. Not opened in a browser.
- Deviation (size cap): the new strings put the eight packs at 523 lines, and JSON cannot take a cap exception, so
  each pack is split: `web/i18n/<lang>.json` (viewer) and `web/i18n/hub/<lang>.json` (`hub.*`). `web/i18n.js` fetches
  and merges both; `scripts/minify-web.py` (hash, export), `.blocks/i18n-add.py` and `tests/i18n.test.mjs` follow.
  `I18N_VERSION` is unchanged by the split; `minify-web.py --check` passes. A custom `__GHOSTDESK_I18N_BASE__` must
  serve `hub/` too.

## Slice 3 — Android cast cache and source

- Files: `android/app/src/main/java/com/ghostdesk/android/cast/{CastNet,CastCache,CastSource}.kt`.
- Tests: none listed (slice 4 covers them).
- Deviations: `CastSource` is an interface (file, ranged and spooled implementations) so the relay test and the
  playlist code can use it without Android; it also has `direct`, `reaches` and `reason`, and
  `openAddress` for playlist parts. `castUrlPrivate` added; `castGet` takes an optional address classifier for tests.
  Temporary files are unlinked as soon as they are opened, so nothing is left to delete when a cast ends or at the
  next start. `CastSource.kt` is 355 lines, `CastNet.kt` 323.
