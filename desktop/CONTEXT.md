# desktop — context

One job: the single desktop UI for Lightsout on Linux (Electron, React, TypeScript, Bun), in the package `ghostdesk-desktop` (replaces the retired Cairo panel and `web/hub/`). It talks only to the host of this computer.

## Layers

- `src/shared/` — shared types (`AppState`, `TailscalePeer`), API contract (`api.ts`), and pure JS hub model modules moved from `web/hub/` (`src/shared/hub/{hub-model,chat-model,link-model,remote-wire,remote-pad,cast-model,folders-model,walkie-model,av-model}.js`).
- `src/main/` — Electron's main process: `window.ts` (sandbox, content policy, one instance), `host.ts` (`callHost`: the closed list of calls to `127.0.0.1` with the local key), `calls.ts` (includes `copyControlUrl` and `peersState` for `GET /api/peers`), `state.ts` (`followState`, `expect(access, action)` map for `'open' | 'copy'`, 15 s `GET /api/peers` polling), `main.ts` (`openPeer`, `copyPeerUrl`, clipboard write after `webAddress()` check), `autostart.ts`, `leaving.ts`.
- `src/preload/` and `src/shared/api.ts` — `window.ghostdesk` and its types, the only way between page and main process.
- `src/ui/` — the page. It imports `shared/` (including `shared/hub/*`) and modules of `web/` (`pad/`, `ghost.js`, `tokens.css`), never `main/`. Includes `devices/deviceModel.ts` (`tailscalePeers`), `DeviceList.tsx` (`Tailscale` section + `Asleep` deduplication), `PeopleRows.tsx` and `PersonPage.tsx` (requests, friends and strangers as people, from `peopleGroups`; friend calls go by the person's `key`), `DevicePage.tsx` (3-dots `Copy remote desktop URL` menu on computers and `PeerPage`), `settings/Node.tsx` and `NodeLog.tsx` (this computer as a node, contract R7: `services.node` of the hub state, `node/{set,clear,log}`), `settings/Internet.tsx` (reached over the Internet: `services.net`, `net/set`), `devices/FindPerson.tsx` ("Add by username", `net/find`; whom we asked stands under `Friends`), `settings/AddCode.tsx` (QR codes to add a friend or an own device, drawn by `parts/QrCode.tsx`; also opened from the bar of the device list). Its words are in `src/ui/words/` (nine languages), the common ones in `web/i18n/`.
- Chat: `src/ui/chat/` (list, conversation, composer, emoji, media), `src/ui/walkie/` for channels, opened from the chat list. Chats is the first tab. Hub calls `chat/*`; media and photos pass through `bridge().media` and `bridge().sendPhoto`.
- Calls (contract R9): `src/ui/call/` — `peer.ts` (`CallPeer` around `RTCPeerConnection`: sound, camera, screen, never renegotiated), `useCall.ts` (held once by `shell/Shell.tsx`: tracks, signals by `n`, `call/*`, question before the window closes), `CallPage` (the place `call` in `nav.ts`), `CallBar`, `Ringing`, `AskScreen` (a question for this screen or control of it), `SharedScreen` (the other screen, letter box mapping, pointer and keys over `remote` once allowed). A look at an own device is mode `screen`: taken and shared without a question; `main/calls.ts` `shareArea` tells the host which display is shared. The host rings and passes the signals on; `main/window.ts` gives microphone, camera and screen only through `mayUseMedia` (`main/calls.ts`).
- `build.ts` makes `dist/` with three calls of `Bun.build`.

## Invariants and gotchas

- The local key and grant tokens never leave the main process: not to the page, a log or an error text (copied URLs with tokens go directly to `clipboard.writeText()` inside `main.ts` after `webAddress()` validation). The page names a function and never a path. No network from the page's scripts (WebRTC of a call apart), no permission but the media of a call, no `dangerouslySetInnerHTML` (a test searches for it).
- Text from other devices is shown as plain text (`shownName`).
- A closed, hidden or crashed window ends the remote, the talk and the picture it began. A call goes on while the window is hidden; a closed or crashed window ends it, after a question.
- Electron's runtime comes with `bun node_modules/electron/install.js`. The packaged program must not be called `electron`, and `chrome-sandbox` must be root's with mode 4755; never `--no-sandbox`.
- Version: the same as `VERSION` (`tests/version.test.mjs`).

## Applies

- `icm/_rules/05-security-and-secrets.md`, `icm/_rules/10-i18n-and-accessibility.md`, `icm/_rules/11-stack-adapters.md` (commands, versions)
- Checks: `.blocks/{desktop-shots,desktop-start,desktop-deb}.py`
