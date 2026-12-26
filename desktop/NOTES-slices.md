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

## Slice 17 — Design parts, devices and requests

- Files: `desktop/src/ui/{theme,parts,shell,devices,requests}/`, `ui/{i18n,web,act,nav,drop,format}.ts`, `desktop/test/{devices.test.tsx,sample-state.json}`,
  `.blocks/desktop-shots.py`, `.blocks/INDEX.md`, `web/i18n.js`, `web/i18n/*.json` (81 words `desk.*`, `I18N_VERSION`).
- Deviations:
  - `tokens.css`, `ghost.js` and `ghost.css` are bundled straight from `web/`; there is no copy in `ui/theme/`.
  - `ui/web.ts` is the one place that names what is taken from `web/`, with types.
  - The page has no network, so `ui/i18n.ts` hands the packs to `web/i18n.js` in place of `fetch`.
  - Buttons are 36 px to look at and 44 px to hit; `desktop-shots` measures what a click really meets.
  - The rail is 72 px, not 64: "Einstellungen" and "Conversations" do not fit less. The walkie-talkie is called `Radio` there.
  - Besides the list of the plan: a drop place for files, `Now` (transfers, control, last message), sleeping computers with `Wake`, the bar of the
    direct Wi-Fi connection (`web/hub/link.js`), and removing or pairing again.
- Verified: `types`, 16 tests, `build`, `tests/i18n.test.mjs`; `desktop-shots` at 1180x760, 1280x800 and 420x640: no error, no overflow, no small target.

## Slice 18 — Control, remote and `View screen`

- Files: `desktop/src/ui/{remote,screen}/`, `desktop/test/{keys,picture}.test.tsx`, `ui/{App,main,web}`, 22 words. `shared/api.ts` and `main/host.ts` had the
  calls since slice 16 (`connect`, `remote*`, `screen*`, `picture`).
- `remote.js` → desktop: `remote/open` and `remote/close` on entering, leaving and hiding; `remote/events` from trackpad, mouse buttons, ring, keys, typing and
  gamepad; `remote/stop` in `Now` of the device.
- Deviations:
  - More files: `remote/{useRemote.ts,HoldButton.tsx}`, `screen/zoom.ts`.
  - Losing the focus lets everything go but keeps the channel; hiding the window ends it. The browser page ends it on both.
  - The arrow keys of this computer do not move the ring by themselves: "Use this keyboard" sends them, and Escape with them.
  - The pad of `web/pad/pad.js` has no end, so it is made once and moves with its page.
  - At 420x640 the viewer's upright layout of the controller lets a stick and X overlap a little: it is made for taller screens. It can be moved in `Edit layout`.
- `screen` is coded against C10 and the page text of slice 13 and was only seen with a fake host.
- Verified: `types`, 29 tests, `build`, `desktop-shots` for each view at both sizes: no error, no small target (the picture itself is wider than the window when zoomed).

## Slice 19 — Chat, folders, sound and cast

- Files: `desktop/src/ui/{chat,folders,av,cast}/`, `ui/shell/Shell.tsx`, `ui/parts/Menu.tsx`, `desktop/test/{chat,folders,cast}.test.tsx`, 18 words.
- Every `post(…)` of the hub page and its place in the window:

| Hub page | Call | Place |
|---|---|---|
| `chat.js` | `chat/open` (thread, and none) | opening and leaving a conversation, hiding the window |
| | `chat/send` | field of the conversation, Enter |
| | `chat/clear`, `chat/block`, `chat/unblock` | three dots of the conversation |
| `shares.js` | `folder/pick` (folder) | `Share a folder`, with the app's own dialog |
| | `folder/add` | after choosing; its sheet opens at once |
| | `folder/edit` (level, devices), `folder/remove` | sheet of the share |
| `folders.js` | `folder/browse` | Folders › a device, `Try again` |
| | `folder/list` (open, path, more) | names, path, `Show more` |
| | `folder/pick` (files), `folder/put` | `Upload` with the app's own dialog, or dropping files |
| | `folder/get`, `folder/rename`, `folder/delete`, `folder/mkdir` | signs of a line, `Delete selected`, plus in the head |
| | `folder/cancel` | bar of the transfer |
| `av.js` | `av/start`, `av/stop`, `av/mute`, `av/volume`, `av/all`, `av/camera` | Sound & camera of a device, one card each |
| `cast.js` | `cast/pick` | `Choose a file`, with the app's own dialog |
| | `cast/start` | `Cast` |
| | `cast/cmd` (play, pause, seek) | player, and the bar below every other page |
| | `cast/add`, `cast/drop`, `cast/stop` (all, one channel) | player, `Playing on this computer`, bar |

- Deviations: the host's file dialogs (`folder/pick`, `cast/pick`) are not used, so zenity or kdialog is not needed. More files: `chat/chat.css`,
  `folders/{FolderList,FileDialogs}.tsx`, `folders/useVisit.ts`, `cast/useClock.ts`, `av/media.css`.
- A web address in a message is a button that names message and number (slice 16).
- Verified: `types`, 43 tests (one searches `src/ui` for ways to put HTML into the page), `build`, `desktop-shots` for each view at both sizes: no error,
  no overflow, no small target.
