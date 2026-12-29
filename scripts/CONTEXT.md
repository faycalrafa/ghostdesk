# scripts — context

One job: web asset minification, local `.deb` packaging wrapper, and release helper scripts.

## Public interfaces

- `minify-web.py` — minifies staged `web/` HTML/CSS/JS during packaging.
- `build-relay-bin.sh` — builds the static `lightsout-relay` binary via Docker into `dist/relay/` (or `--out`) and checks it is statically linked.
- `build-local-deb.sh` — builds Release Full + Headless CLI binaries (and `lightsout-relay` when Docker is running), runs `ctest`, and emits `.deb` packages into `dist/`; with Bun installed also `ghostdesk-desktop`.
- `generate-latest-json.mjs`, `extract-changelog.py` — release metadata helpers.

## Invariants and gotchas

- Scripts must fail fast (`set -euo pipefail`) and never write build outputs outside `linux/build*` or `dist/`.
- No macOS scripts (`build-macos.sh` dropped).

## Applies

- `icm/_rules/08-git-and-release.md` — release packaging discipline
- `icm/_rules/11-stack-adapters.md` — exact `.deb` build commands
