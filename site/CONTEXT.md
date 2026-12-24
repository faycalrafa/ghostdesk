# `site/` — module contract

- **Owns:** Public single-page GitHub Pages landing site (`index.html`) advertising GhostDesk with one-line `install.sh` copy widget and dynamic latest-release download cards.
- **Must not:** Bundle build tooling, leak secrets, or add tracking scripts/telemetry.
- **Stack:** Static HTML + Tailwind CSS CDN + Font Awesome 6 CDN (`icm/_rules/11-stack-adapters.md`).
- **Checks:** File size ≤ 500 lines (`python3 -I icm/_tools/check_caps.py`), valid HTML, zero legacy brand references.
- **Links:** Parent [`CONTEXT.md`](../CONTEXT.md), deployment workflow `.github/workflows/pages.yml`.
