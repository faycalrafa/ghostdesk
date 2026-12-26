# Notes for slices 16 to 20

For the orchestrator: merge into `icm/specs/03-implement/output/{changes,check}.md`, then delete this file.

## Slice 16 — Desktop app shell and host bridge

- Files: `desktop/{package.json,bun.lock,tsconfig.json,build.ts}`, `desktop/src/{main,preload,shared,ui}/`, `desktop/test/{host.test.ts,fakeHost.ts,bun.d.ts}`,
  `.blocks/desktop-start.py`, `.blocks/INDEX.md`, `icm/_rules/11-stack-adapters.md`.
- Versions: Electron 45.8.2, React 19.3.1, TypeScript 7.1.2, `@types/{node 26.6.12, react 19.3.4, react-dom 19.3.0}`. No other package.
- The branch was fast-forwarded to local `main` (2b7b631) before the first commit: the plan and `web/pad/` were only there.
- Deviations:
  - More files than listed: `main/calls.ts` (the builders and their checks), `main/system.ts`, `shared/state.ts` (types).
  - `.gitignore` is unchanged: `node_modules/` and `dist/` are already in it.
  - Electron 45 no longer downloads its runtime when it is installed, so `trustedDependencies` alone brings no `electron/dist`.
    `bun node_modules/electron/install.js` does (checked against the package's checksums); Node 20 cannot run that script.
  - The address of an allowed request to control carries the permission. The main process opens it and takes it out of the state.
  - A web address in a chat message is opened by message id and number: the main process reads it from the state it received itself.
  - The host already shows a notice with buttons for every request, so a second one would be noise. While the window is not in front, its
    task bar entry asks for attention instead (slice 17, step 4).
  - Mouse capture (`pointerLock`) is a permission, and every permission is refused: the trackpad has no "Capture mouse".
- Verified: `types`, `bun test` (8 pass), `build`; `desktop-start` against a fake host: sandbox on, no Node in the page, network closed, inline
  script blocked, unknown call refused, microphone refused, key in neither page nor log.
