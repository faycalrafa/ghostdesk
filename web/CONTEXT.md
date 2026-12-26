# web — context

One job: zero-framework ES module browser viewer styled strictly in GhostDesk's Linear / Obsidian Dark aesthetic.

## Public interfaces

- `index.html` — stage, connection card, dock, menus, gamepad layer, `dialog#panel`, `dialog#gdIssueDialog`. New modules need a `modulepreload` link here.
- Stylesheets, in load order: `tokens.css`, `style.css`, `theme.css`, `surfaces.css` (shared surfaces, rows, connection card), `dock.css` (dock, menus, HUD, reveal handle), `controls.css` (Control Center), `gamepad.css`.
- Start-up and session: `app.js`, `session.js`, `api.js`, `codec.js`, `stream-health.js` (`nextBuffer` for the picture buffer, `createWeakNetworkDetector` with its cause; pure, no imports), `display-mode.js`, `presentation-watchdog.js`, `ghostdesk-ui.js` (status polling, connection card controls).
- Panels and chrome: `panels.js`, `control-center.js`, `session-controls.js` (status, session and host controls), `panel-stream.js`, `dock-menu.js`, `display-switcher.js`, `overlay.js` (HUD, diagnostics), `mobile-ui.js`, `quality.js` (resolution, refresh rate, limits, migration), `quality-menus.js` (both menus and Data Saver, on the connection card and in the Control Center).
- Input: `input.js` (includes `keyHold`/`keyRelease`), `input-sender.js`, `input-touch.js`, `input-soft-keyboard.js`, `zoom.js`.
- Gamepad: `gamepad.js` (menu, play mode), `gamepad-model.js` (presets, layout, mapping), `gamepad-physical.js` (controller paired with the phone), `gamepad-view.js`, `gamepad-edit.js`, `gamepad-mapping.js`, `gamepad-wire.js` (`0x20`-`0x22` messages).
- Gamepad page of the apps: `pad/{index.html,pad.js,pad.css}` (`mountPad`) with `gamepad-logic.js` (the pure parts of `gamepad.js`). The Android app takes it as assets, the desktop app imports it; the host does not serve it.
- Local hub page: `hub/index.html`, `hub/hub.js` (device list, one device, prompts; `HUB_TABS` gets one line per feature; pages `chat.js`, `remote.js`, `walkie.js`, `folders.js` with `shares.js`, `av.js`, `cast.js`, each with its pure model or wire module; `link.js` with `link-model.js`: the direct-connection banner and the Bluetooth switch), `hub/hub-api.js` (`hubState`, `hubPost`), `hub/hub-model.js` (pure, no imports), `hub/hub.css`. Served to this computer only; the panel's `⋯` button opens it.
- Cast player: `cast/index.html`, `cast/cast.css`, `cast/cast.js` (`correction`, `textsFor`; its own strings in the eight locales, as only its folder and the mascot reach a receiver), `cast/hls.light.min.js` (see `cast/THIRD_PARTY.md`). Served by the casting device, not by the host's web server; `scripts/minify-web.py` copies `ghost.js` beside it.
- Transfer: `transfer.js`, `transfer-clipboard.js`, `transfer-queue.js`, `clipboard-data.js`.
- Mascot: `ghost.js` (`ghostSvg`, `setGhost`, no imports) with `ghost.css` (loaded after `surfaces.css`); moods in `icm/_rules/14-mascot.md`.
- `i18n.js` (English dictionary) and `i18n/*.json` (8 locales, packaged with the viewer and loaded from `/i18n/` on the host; the `hub.*` strings in `i18n/hub/*.json`).
- App bridge `window.GhostDeskAndroid`: clipboard, `openHosts`, `gamepadSupported`, `vibrate`. The app calls `window.__ghostdeskBack()` and `window.__ghostdeskController(state)`.

## Data and state

- Viewer preferences stored in `localStorage` (`ghostdesk.quality`: `saver` or `<resolution>-<refresh>`; `ghostdesk.quality.last`: what turning Data Saver off returns to; `ghostdesk.hideVirtualMouse`, `ghostdesk.gamepad.preset`, `.layout.v1.<preset>.<orientation>`, `.mapping.v1`); live status from `/api/status`.
- Window events: `ghostdesk:quality`, `ghostdesk:gamepad-mapping`.

## Invariants and gotchas

- Strictly obey design tokens in `icm/_rules/11-stack-adapters.md` (no blue chrome, no neon gradients, no glow shadows).
- No Apple App Store meta tags or legacy external links.
- Every visible string and `aria-label` uses `t(key)`, with a real translation in all eight locales.
- `.blocks/web-shots.py` renders the screens and reports overflow and small touch targets.
- Keep all JS/CSS/HTML modules <= 500 lines (ported upstream >500 lines carry `cap-exception:`).

## Applies

- `icm/_rules/10-i18n-and-accessibility.md` — ARIA, keyboard nav, i18n keys
- `icm/_rules/11-stack-adapters.md` — exact color tokens and radii
