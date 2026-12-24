# web — context

One job: zero-framework ES module browser viewer styled strictly in GhostDesk's Linear / Obsidian Dark aesthetic.

## Public interfaces

- `index.html` — viewer stage, connection card, toolbar, session/stream/settings inspector dialog.
- `tokens.css`, `base.css`, `viewer.css`, `panels.css`, `touch.css` — modular styles (each <= 500 lines).
- `panel-session.js`, `panel-settings.js`, `panel-stream.js`, `panels.js`, `dock-menu.js` — session mode, power/unlock, presets, Top Layer modal panels, compact mobile dock overflow dropdown menu, and Faycal Rafa About UI.

## Data and state

- Viewer preferences stored in `localStorage`; live status polled/fetched from `/api/status`.

## Invariants and gotchas

- Strictly obey design tokens in `icm/_rules/11-stack-adapters.md` (no blue chrome, no neon gradients, no glow shadows).
- No Apple App Store meta tags or legacy external links.
- Keep all JS/CSS/HTML modules <= 500 lines (ported upstream >500 lines carry `cap-exception:`).

## Applies

- `icm/_rules/10-i18n-and-accessibility.md` — ARIA, keyboard nav, i18n keys
- `icm/_rules/11-stack-adapters.md` — exact color tokens and radii
