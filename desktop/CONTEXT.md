# desktop — context

One job: the GhostDesk window for Linux (Electron, React, TypeScript, Bun), in the package `ghostdesk-desktop`. It talks only to the host of this computer.

## Layers

- `src/main/` — Electron's main process: `window.ts` (sandbox, content policy, one instance), `host.ts` (`callHost`: the closed list of calls to `127.0.0.1` with the local key), `state.ts` (`followState`), `autostart.ts`, `leaving.ts`.
- `src/preload/` and `src/shared/api.ts` — `window.ghostdesk` and its types, the only way between page and main process.
- `src/ui/` — the page. It imports `shared/` and pure modules of `web/` (`hub/*-model.js`, `hub/remote-wire.js`, `pad/`, `ghost.js`, `tokens.css`), never `main/`. Its words are in `src/ui/words/` (nine languages), the common ones in `web/i18n/`.
- `build.ts` makes `dist/` with three calls of `Bun.build`.

## Invariants and gotchas

- The local key never leaves the main process: not to the page, a log or an error text. The page names a function and never a path. No network, no permission, no `dangerouslySetInnerHTML` (a test searches for it).
- Text from other devices is shown as plain text (`shownName`).
- A closed, hidden or crashed window ends the remote, the talk and the picture it began.
- Electron's runtime comes with `bun node_modules/electron/install.js`. The packaged program must not be called `electron`, and `chrome-sandbox` must be root's with mode 4755; never `--no-sandbox`.
- Version: the same as `VERSION` (`tests/version.test.mjs`).

## Applies

- `icm/_rules/05-security-and-secrets.md`, `icm/_rules/10-i18n-and-accessibility.md`, `icm/_rules/11-stack-adapters.md` (commands, versions)
- Checks: `.blocks/{desktop-shots,desktop-start,desktop-deb}.py`
