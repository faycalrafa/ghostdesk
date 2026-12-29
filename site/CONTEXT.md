# `site/` — module contract

- **Owns:** Public GitHub Pages landing site: `index.html` (one-line `install.sh` copy widget, latest-release download cards) and `features.html` (details and limits of the newer features), and `r/`, the page of the control link (contract R15, `icm/docs/reach.md`): `link.js` (keys, sealed events, one visit), `relay.js`, `input.js`, `main.js`, and the vendored `vendor/secp256k1.js`.
- **Must not:** Bundle build tooling, leak secrets, or add tracking scripts/telemetry.
- **Invariants:** Update the page in the same change as anything user-visible (`icm/_rules/03-docs-and-context-sync.md` §2; checked by `tests/site.test.mjs`). On every release, refresh it with the latest release data (version fallback, What's New highlights, features, and asset links), verified on mobile (360px) and desktop (1280px) with zero horizontal overflow or visible native scrollbars.
- **Stack:** Static HTML + Tailwind CSS CDN + Font Awesome 6 CDN (`icm/_rules/11-stack-adapters.md`). `r/` is plain ES modules with no foreign file, no storage and a strict content policy; it is English only and tested by `tests/control-link.test.mjs`.
- **Checks:** File size ≤ 500 lines (`python3 -I icm/_tools/check_caps.py`), valid HTML, zero legacy brand references except the credit to TailRemote in the footers, which stays.
- **Links:** Parent [`CONTEXT.md`](../CONTEXT.md), deployment workflow `.github/workflows/pages.yml`.
