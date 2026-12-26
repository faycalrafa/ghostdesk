# Specification — UI/UX transformation (2.3.0)

Status: approved 2026-12-26 by Faycal Rafa

## Goal

Make GhostDesk feel like one well-made app on the phone and on the computer. The phone app gets a clear structure
(Devices, Chats, Folders, Settings), a walkie-talkie that is swiped in from the left, compact remote control screens and
the viewer's own gamepad. A new action, `View screen`, returns a full-resolution picture of a device's screen. The
computer gets a new desktop app (Electron, React, TypeScript, built with Bun) in place of two separate interfaces, the
Cairo panel and the browser hub page. The C host, its protocols and the headless package stay as they are.

## What was found (Pixel 5, Android 14, 1080x2340, 2.2.0 release build, 2026-12-26)

| # | Screen | Finding | Evidence in code |
|---|---|---|---|
| F1 | Remote | Title, Wi-Fi/Bluetooth buttons and tabs use about a quarter of the height before the first control | `RemoteScreen.kt` `WayChoice`, `TabRow` |
| F2 | Keyboard | One big empty box; no Esc, Tab, Ctrl, Alt, Super, arrows or F keys; no pointer | `TypingPane.kt` |
| F3 | Gamepad | Other shapes, places and labels than the viewer's; arrows are text; no layout editor; no Generic | `GamepadPane.kt`, `GamepadParts.kt` against `web/gamepad-view.js` |
| F4 | Walkie-talkie | `Invite` opens a list below the visible area: nothing seems to happen. `Leave` and `Volume key talks` are hidden there too | `WalkieScreen.kt` `Inside`, `Invitees` |
| F5 | Walkie-talkie | While typing a channel name the keyboard covers `Open a channel` | `WalkieScreen.kt` `Lobby` |
| F6 | Hub | The walkie-talkie takes the best place of the list; most of the screen is empty | `HubScreen.kt`, `WalkieEntry` |
| F7 | Hub | `Folders I share` can only be reached at the end of the settings sheet. No reason for it is recorded | `SettingsSheet.kt` |
| F8 | Settings | One long sheet mixes appearance, account, privacy, devices, folders, updates and logs | `SettingsSheet.kt` |
| F9 | Shared folders | Every folder shows all its options at once; the path is shown as `primary:Download/…` | `SharesScreen.kt` |
| F10 | Device menu | Seven equal entries, no picture of the screen, and `Paste to clipboard` beside features | `DeviceCard.kt` `CardMenu` |
| F11 | Sound, Cast | Small forms at the top of an empty page | `AvScreen.kt`, `CastScreen.kt` |
| F12 | Viewer | The stats pill lies over the dock in the pictures of `.blocks/web-shots.py` | `web/dock.css`, `#statsHud` |
| F13 | Computer | Two interfaces: a Cairo panel and a browser page. The page's remote is a column of loose buttons that needs scrolling at 1280x800 | `linux/src/panel/`, `web/hub/` |

## Requirements

### Phone

1. A bottom bar has Devices, Chats (with the unread count), Folders and Settings. The top bar of Devices keeps only the
   title and `Add by link`. Refresh is a pull downwards. The Bluetooth remote is an entry of Devices' overflow menu.
2. On Devices, swiping right anywhere on the list, or on a handle, brings in the walkie-talkie from the left. The handle
   sits at the middle of the left edge, 20 dp wide and 64 dp high with the walkie-talkie icon, and has a touch area of
   48 x 96 dp. It shows a dot while a channel is open. Tapping it does the same. Back, or swiping left, returns. The
   swipe is off while the talk key is held and on a television, where the start screen keeps its entry.
3. The walkie-talkie is one screen without scrolling at 360 x 640 dp and font scale 1.0: channel name and member
   count, members as round initials with the speaker marked, a large talk key, and `Invite` and `Leave` always visible.
   At font scale 1.5 only the members may scroll.
4. `Invite` opens a bottom sheet with own devices and friends: online first, offline ones greyed out, and a state for each
   (`Invite`, `Invited`, `In the channel`). `Open a channel` opens a dialog whose button stays above the keyboard.
   `Volume key talks` is in a small settings sheet of the walkie-talkie.
5. `Folders` has two parts, `Shared by me` and `From my devices`. A share is one row (name, readable path, who and what);
   tapping it opens a sheet with level, devices and `Stop sharing`. Settings no longer has `Folders I share`.
6. Settings is a page of groups, each opening its own page: Account and devices, Privacy, Remote control, Connection,
   Appearance, Updates, About and logs. Every present setting stays, with the same stored name and value.
7. The remote's Wi-Fi/Bluetooth choice is one icon button in the top bar that opens a menu. Remote, trackpad, keyboard
   and gamepad are icon buttons with labels in one row of at most 48 dp. Content starts at most 112 dp below the
   status bar.
8. The keyboard screen has, from top to bottom: a trackpad of at least 140 dp with left and right buttons, a row
   Esc, Tab, arrows, Del, and a row Ctrl, Alt, Shift, Super, Fn, F1–F12 (the last two switch the first row). A modifier tapped
   once holds for the next key, tapped twice until tapped again. A letter typed on the phone's keyboard with a modifier
   held is sent as that key with the modifier. It works over Wi-Fi and Bluetooth.
9. The gamepad of the remote screen is the viewer's gamepad: the same modules draw it, so shape, place, presets (Xbox,
   PlayStation, Generic) and the layout editor are the same. The layout is stored apart from the viewer's, because the
   two pages have different origins. A real controller still takes over.
10. The three dots of a device open a sheet: the name with its state, then `View screen`, `Control`, `Remote`, `Chat`, `Send files`,
    `Folders`, `Sound & camera`, `Cast` as large buttons, then the rare actions (`Paste to clipboard`, `Edit`, `Pair again`,
    `Add friend`, `End friendship`, `Remove`) as a list.

### `View screen`

11. It fetches one PNG of the other device's screen at its full pixel size and shows it with pinch zoom, `Refresh`, `Save`
    and `Share`. It works from phone and computer, on Linux computers and phones with Android 11 or newer.
12. Own devices are let in; a friend is asked every time; a stranger gets `unpaired`. It needs a fast route (`slow` over
    Bluetooth). The device whose screen was taken shows a notification, `<name> looked at this screen`, each time.
13. A phone needs GhostDesk's accessibility service; without it the asker reads how to switch it on. Protected windows stay
    black, as Android decides. A locked phone or computer answers `unavailable`. At most 32 MiB, 15 s, one at a time.
14. The picture is kept in memory only, and is written to a file only by `Save` or `Share`.

### Computer

15. `ghostdesk-desktop` is a separate package that needs `ghostdesk` of the same version. The tray's `Open` and
    `ghostdesk panel` start it when it is installed and the Cairo panel otherwise. `ghostdesk panel --classic` always starts the
    Cairo panel. The headless package is unchanged.
16. It offers what the panel and the hub page offer today: devices and requests, control, remote (trackpad, keys,
    gamepad), chat, folders both ways, sound and camera, cast, walkie-talkie, `View screen`, the direct link with its session
    code, account, who may reach this computer, start at login, Bluetooth, and updates.
17. Layout: a 64 px icon rail (Devices, Chats, Folders, Walkie-talkie, Settings), a list, and the content. At 1280x800 no
    main view needs scrolling for its primary action. The smallest window is 420x640, where list and content alternate.
18. The window never holds the local key: only Electron's main process reads it. The page has no Node access, a strict
    content policy, no remote content, and may only call listed host functions.
19. English and the eight existing languages, keyboard use, visible focus and reduced motion, as the web hub today.

### Everywhere

20. One set of names, colours and icons on phone and computer, taken from `web/tokens.css` and `theme/`. Animations last at
    most 250 ms and stop when the system asks for less motion.
21. F12: the stats pill never covers the dock.

## Edge cases

- Left edge: Android's Back gesture starts there. The handle's area is excluded from it (Android allows 200 dp for each
  edge); the rest of the edge stays Back, and the swipe over the list needs no edge.
- A device on 2.2 answers `invalid` to `screen`: the asker reads "Update GhostDesk on <name>."
- Desktop portal: the first picture of a KDE or GNOME computer without a saved permission would ask on that computer; it
  is refused with `permission` instead, and the text says to start screen sharing once.
- Electron on Ubuntu 24.04 needs its sandbox helper installed setuid root; the package sets this. `--no-sandbox` is never used.
- The host is not running, or restarts: the desktop app shows this with `Start GhostDesk` and connects again by itself.
- Update from 2.2: settings, shares, channels, layouts and pairing stay. No file format changes.

## Out of scope

- Windows, iOS, new languages, a light theme of the desktop app, removing the Cairo panel or `web/hub/`.
- Live video in the desktop app: `Control` opens the viewer in the browser as today.

## Acceptance

- Every automated suite of `icm/_rules/11-stack-adapters.md` passes, with the new ones.
- On a phone: pictures of every screen at font scale 1.0 and 1.5, taken with the new block `phone-shots`, show no clipped or
  covered control; F1 to F11 are gone.
- By hand, phone and computer: swipe to the walkie-talkie, invite, talk; type Ctrl+C from the phone; play one minute with the
  gamepad; `View screen` in both directions.
