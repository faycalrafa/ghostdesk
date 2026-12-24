# Changes

## Slice 1 — Single quality setting

- Files changed: `web/quality.js` (new), `web/app.js`, `web/session.js`, `web/panels.js`,
  `web/overlay.js`, `web/panel-stream.js`, `web/ghostdesk-ui.js`, `web/index.html`, `web/i18n.js`,
  `web/i18n/*.json` (8).
- Tests added: `tests/quality.test.mjs` (migration order, load/save, params, max size).
- Notes:
  - `ghostdesk-ui.js` passes the shown display's saved prefs to `loadQuality`. It runs before
    `selectDisplay`, so without them it would store `native` and lose a legacy Data Saver choice.
  - The diagnostics line is now `mode=<quality id>`.
  - The `dataSaver` grep also prints the two arguments passed to `resolveSlowConnectActions`
    (`web/session.js`, `web/overlay.js`).
  - `I18N_VERSION` updated to `05c7383ce4e6` (reported by `scripts/minify-web.py --check web`; the web
    smoke test does not check it).
  - The web smoke presentation watchdog check is flaky before and after this slice: on identical
    exports, HEAD failed 2 of 14 runs and this slice 3 of 14.
