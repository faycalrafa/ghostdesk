# `site/` — module contract

- **Owns:** Public single-page GitHub Pages landing site (`index.html`) advertising GhostDesk with one-line `install.sh` copy widget and dynamic latest-release download cards.
- **Must not:** Bundle build tooling, leak secrets, or add tracking scripts/telemetry.
- **Invariants:** Update `site/index.html` on every release with the latest release data (version fallback, What's New highlights, features, and asset links), verified on mobile (360px) and desktop (1280px) with zero horizontal overflow or visible native scrollbars.
- **Stack:** Static HTML + Tailwind CSS CDN + Font Awesome 6 CDN (`icm/_rules/11-stack-adapters.md`).
- **Checks:** File size ≤ 500 lines (`python3 -I icm/_tools/check_caps.py`), valid HTML, zero legacy brand references.
- **Links:** Parent [`CONTEXT.md`](../CONTEXT.md), deployment workflow `.github/workflows/pages.yml`.
