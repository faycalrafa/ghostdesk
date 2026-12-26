# Verify — UI/UX transformation (2.3.0)

- Requirements 1 to 21: built. Suites: see `check.md`.
- Real devices (Pixel 5 and this computer): new structure, walkie-talkie handle and swipe, remote, keyboard, gamepad page, `View screen` phone to computer, both packages installed, desktop app started.

## Not tried by hand

- `View screen` of the phone (its accessibility service is off), from the desktop app, and a friend's request; talking and inviting between two devices; Ctrl+C typed from the phone; a game with the gamepad; sound, casts and files in the desktop app; font scale 1.5 on the phone; television; what 2.1.0 and 2.2.0 left open.

## Audit findings

- Low, accepted: Electron's fuses are as delivered; a program of the same user could read the local key anyway.
- Low, accepted: a desktop that no longer accepts a saved screen permission can show its own question when a picture is asked for.
- Low, accepted: a phone that forbids GhostDesk's notifications does not tell its owner about a picture.
- Checked: who may take a picture (at the request, at open, before each try), limits, time, wiping, no-store, the local key only in Electron's main process, the page's policy and sandbox, `chrome-sandbox` 4755, the gamepad page's requests, the accessibility text.
