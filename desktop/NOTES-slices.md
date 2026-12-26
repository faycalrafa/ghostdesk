# Notes for slices 16 to 21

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
  `.blocks/{desktop-shots,i18n-add}.py`, `.blocks/INDEX.md`, 81 words `desk.*`.
- Deviations:
  - `tokens.css`, `ghost.js` and `ghost.css` are bundled straight from `web/`; there is no copy in `ui/theme/`.
  - `ui/web.ts` is the one place that names what is taken from `web/`, with types.
  - The words `desk.*` (228 in all) are in `ui/words/<language>.json`, not in `web/i18n/`: there they took the eight packs over 500 lines, and the viewer
    and the phone would have loaded words they never show. `web/i18n*` is unchanged; `i18n-add` puts `desk.*` in the right place. (The commits of slices 17
    to 19 still have them in `web/i18n/`; the last commit moves them.)
  - The page has no network, so `ui/i18n.ts` hands the packs to `web/i18n.js` in place of `fetch`.
  - Buttons are 36 px to look at and 44 px to hit; `desktop-shots` measures what a click really meets.
  - The rail is 80 px, not 64: "Einstellungen" does not fit less. The walkie-talkie is called `Radio` there.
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

## Slice 20 — Walkie-talkie and settings

- Files: `desktop/src/ui/{walkie,settings}/`, `src/main/{autostart,leaving}.ts`, `main/main.ts`, `desktop/test/{walkie,settings}.test.tsx`, `desktop/test/words.test.ts`, 107 words.
- `walkie.js` → window: `walkie/on` switch and `Turn on`; `walkie/scan` while the lobby is shown; `walkie/create` `Open a channel`; `walkie/join`; `walkie/invite`
  sheet `Invite`; `walkie/leave`; `walkie/talk` key, Space or a click. New here: `walkie/callsign` (foot of the list) and `walkie/kick` (owner, on a member).
- `link.js` → window: `link/cancel` bar above the page (slice 17); `link/bluetooth` and `link/bluetooth-on` in Settings › This computer.
- Every action of `tr_panel_*.c` and its place:

| Panel | Action | Place |
|---|---|---|
| `actions.c` | start the host | start picture `Start GhostDesk` |
| | stop the host | Settings › This computer |
| | share tab Tailscale, copy its address | Settings › Direct link › Tailscale |
| | share tab Direct, switch | Settings › Direct link |
| | port, address choice, copy link, copy code | Settings › Direct link |
| | show and hide the code, new code | Settings › Direct link |
| | disconnect a device | Settings › Direct link, and `Now` of the device |
| | start at login | Settings › This computer |
| | check, install, later, notes of an update | Settings › Updates; a dot on Settings |
| | problem details, copy | Settings › About |
| | "Open an AI helper in a terminal" | **not taken over**: the click already only opens the problem details |
| `nearby.c` | connect, ask to connect | `Control` of a computer |
| | cancel an own request | `Now` of the device |
| | allow or refuse control, accept or refuse files | request above the page |
| | cancel a transfer | `Now` of the device |
| | pair again | `Manage` of the device |
| | more (opens the hub page) | not needed: the device page |
| `drop.c` | drop files on a device | drop place of the device page (not on its line in the list) |
| `account*.c` | set up, later | card above the devices; Settings › Account and devices |
| | change, remove account, unpair | Settings › Account and devices |
| | who can reach this computer | Settings › Privacy |
| `peer_actions.c`, `peers.c` | wake a sleeping computer | `Asleep` in the list |
| | open or copy the address of a Tailscale computer that is no nearby device (no GhostDesk 1.10 or newer) | **missing**: the host's API does not list them |
| `hub.c` | open the hub page | not needed |

- So the Cairo panel can go once Tailscale-only computers are listed by the host.
- Deviations:
  - The look is the window's own dark with amber for speaking, not the olive case of the phone: colours come from `web/tokens.css` only.
  - `leaving.ts`: a closed or crashed window ends the remote, the talk, the open conversation and the picture it began.
  - Asking systemd about start at login runs a program, so the answer is kept for a minute.
  - The details for a problem report leave out the code and the addresses, which the panel copied.
- Verified: `types`, 61 tests (autostart only with a stand-in for `systemctl` and a scratch folder), `build`, `desktop-shots` for each view at both sizes and in
  German, French and Japanese; `desktop-start` with the sample state in real Electron.
- Not verified: anything against a real host or device (sound, files, control, pictures, Bluetooth, updates), starting and stopping the host, start at login on a real
  systemd, native file dialogs, dropping real files, a real controller, a screen reader.

## Before slice 21 — The question for a picture of the screen

- `wish()` in `tr_nearby_notify_access.c`, `hub.promptScreen` (nine languages) in the hub page and the desktop app: "<name> wants a picture of this screen".
  `desk.serviceScreen` is gone. The Android app was not looked at.
- `desk.shot.unavailable` also mentions an update: a 2.2 computer answers `unavailable` to a service it does not know.
- `screen/Picture.tsx`: a channel that arrives after its page was left is given back, unless the page was opened again (the host answers a repeated `shoot`
  with the same channel). A shot that the host forgets before it is here ends in "could not be fetched" instead of waiting for ever.

## Slice 21 — Desktop package and start

- Files: those of the plan, `linux/src/cli_desktop.h`, `.blocks/desktop-deb.py`, `.blocks/desktop-start.py` (`--packaged`), `.blocks/INDEX.md`, `desktop/package.json`
  (`desktopName`), `tests/version.test.mjs`, `install.sh`, `scripts/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`.
- Decisions and deviations:
  - The package brings its own `ghostdesk.desktop` with `NoDisplay=true` and diverts that of `ghostdesk` to `ghostdesk.desktop.distrib`. The name stays because the
    desktop portal knows the host by it.
  - The diversion is taken back on `remove`, `abort-install` and `disappear`.
  - Dependencies are written down, not computed: the computers of CI have no desktop. They were compared with `dpkg-shlibdeps` on Ubuntu 24.04.
  - `default_app.asar` is left out. Languages: the nine, with `en-GB`, `es-419`, `pt-BR` and `pt-PT`.
  - `ghostdesk panel` keeps the Cairo panel for root too (Chromium has no sandbox there). `ghostdesk` without arguments goes the same way as `panel`.
  - `install.sh` removes `ghostdesk` before it installs the new one, which takes `ghostdesk-desktop` with it; it now installs that again when it was there.
  - `scripts/build-local-deb.sh` skips the desktop package where Bun is missing.
- Verified: both Linux builds; CTest without `test_mdns`; `desktop-deb`: contents, then install, host upgrade, upgrade, remove, purge, failed install, failed upgrade and
  removal of both with real `dpkg` in a temporary root under `fakeroot` (with a small stand-in for `ghostdesk`, so that none of its scripts ran). The check fails when
  `abort-install` is taken out of `postrm`.
- Verified: the unpacked package starts against a fake host and ends with its window. Unpacked without root its `chrome-sandbox` cannot be root's, so
  `CHROME_DEVEL_SANDBOX` named Google Chrome's helper; `--no-sandbox` was not used. In a separate `kwin_wayland --virtual` its window has the app id `ghostdesk-desktop`,
  as `StartupWMClass` says.
- Not verified: a real installation, the packaged `chrome-sandbox` itself, the menu, `ghostdesk panel` with the package installed, X11, arm64, the workflows, the
  new part of `install.sh`.
- For the security review: Electron's fuses are as delivered, so `ELECTRON_RUN_AS_NODE` and `--inspect` work for programs of the same user.
