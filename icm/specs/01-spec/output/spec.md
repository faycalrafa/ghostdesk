# Specification — Together: one app for every device in the room (2.0.0)

Status: auto-approved 2026-12-25 (auto-proceed)

## Goal

GhostDesk already finds devices, pairs your own ones, moves files and controls computers. This run
turns those links into everything else people do between devices in one place: chat, remote control
without a picture, game controller, walkie-talkie, shared folders, speaker, microphone, webcam and
casting, also on Android TV. It removes QR codes, gives the apps the ghost mascot, and makes our own
rules faster: few checks while building, one full check and one release at the end.

## Requirements

### A. Way of working

1. A slice runs only its build and the tests of what it changed. The full suites run once per run, in
   `04-verify`. Emulator, screenshot, frame-rate and end-to-end scripts run only when the owner asks.
2. Tests are required for security, wire formats, parsers, storage and permissions, not for screens
   and option combinations. No existing test is deleted, except those of removed features.
3. One run raises the version once and makes one release.
4. Only after everything is done and pushed to `main` does the agent list the new features and ask
   whether the owner wants to test them. It never asks earlier.

### B. Mascot

5. The GhostAssist ghost appears in loading, searching, empty, offline and success screens of the
   viewer, the Linux panel, the new pages and the Android app. It never flies around.
6. The ICM template holds the mascot's one description: every mood with meaning, use, timing,
   reduced-motion form and an animated SVG. A rule there and here demands that a new mood is
   documented in the template before an app uses it.

### C. No QR

7. Linux and Android show no QR code and scan none. The share link stays, can be copied, and opens in
   a browser. Android can still add a computer by pasting its link or address.

### D. Friends

8. "Add friend" on a device of another person asks there once, showing name, username and device code.
   After both agree, chat, walkie-talkie and casting work as in the table. Either side can end it.
9. Friendship never gives remote control, file auto-accept or folder access by itself.

| Service | My devices | Friend | Anybody else nearby |
|---|---|---|---|
| Chat | at once | at once | first message waits for `Accept` or `Block` |
| Remote, trackpad, typing, gamepad | at once | asks each time, or always when switched on for that friend | refused |
| Walkie-talkie, when on at both ends | at once | at once | refused |
| Shared folder | only devices ticked for that folder | only when ticked | refused |
| Use as speaker | at once | asks each time | refused |
| Use as microphone or webcam | asks each time | asks each time | refused |
| Cast to it | at once | asks each time | refused |

### E. Features

10. **Chat:** text between two devices, with delivered marks, history on both, unread counts and
    notifications. Text only; files use the existing sending.
11. **Remote:** `⋯` on a device opens a remote first: volume, mute, play/pause, next, previous, arrows,
    OK, back, home. Tabs switch to trackpad, keyboard and gamepad. The target needs no screen sharing.
12. **Targets:** Linux acts as if a keyboard, mouse and Xbox or PlayStation pad were plugged in.
    Android media and volume keys work at once; arrows, back, home, trackpad and typing need the
    GhostDesk accessibility service, switched on once by its owner.
13. **Bluetooth:** a phone with Android 9 or later can also act as a real Bluetooth remote, keyboard,
    mouse and gamepad for any phone, TV or computer, even without GhostDesk there.
14. **Walkie-talkie:** a switch turns it on. While on, paired devices and friends see that and their
    open channels. Up to 16 devices share a channel; one speaks at a time; voice leaves the device
    only while the button is held, for at most 60 s, and plays at once elsewhere. Members can
    invite others. The look is matte olive on dark, stencil labels, a big push-to-talk key.
15. **Shared folders:** each folder has a list of allowed devices and one level: `Download only`,
    `Download and upload` (never replaces or removes) or `Full` (also rename, replace and delete).
16. **Speaker, microphone, webcam:** play this device's sound on another one; use an Android phone as
    microphone or webcam of a Linux computer. A visible notice shows while a microphone or camera is used.
17. **Cast:** a local video, song or picture, or an online video, goes to up to 5 devices at once.
    Computers open it in the browser, Android in the app. Only the casting device downloads from
    the internet, each part once. Play, pause, seek and stop work from both ends.
18. **Android TV:** the same APK installs on Android TV, has a launcher banner, works fully with the
    TV remote and has a large layout.
19. Linux gives all of this in the panel through `⋯` and a local page in the browser. The headless
    build has the services and `ghostdesk-cli cast`.

## Decisions taken without asking

- **Windows waits entirely**, as asked: it gets none of this and keeps its QR code, because it has no
  nearby sharing to build on. `shared/MiniQr.c` stays for it.
- Everything runs through the existing encrypted connection on port 7445. Nothing new is opened,
  except a temporary port on the casting device.
- A walkie-talkie channel lives on the device that opened it and ends with it.
- Voice and sound travel uncompressed (0.26 and 1.5 Mbit/s), which a local network carries easily.
- The new Linux screens are web pages of the own host, not hand-drawn panel screens.
- `ghostdesk qr` prints the link instead, so scripts do not break. `--no-qr` is accepted and ignored.

## Edge cases

- **Old versions:** 1.10 refuses a new request with `invalid`; the app says "Update GhostDesk there".
- **Connection lost:** chat keeps unsent messages and sends them on return; remote releases every
  key and button; a talk ends; a cast shows the offline ghost and tries again for 30 s.
- **Two people press talk at once:** the channel's owner decides, the other one hears a refusal tone.
- **Rights withdrawn while in use:** unticked folder, ended friendship or removed device ends its
  connections within a second.
- **Folder safety:** `..`, links that lead outside, device files and hidden temporary files are refused.
- **Phone asleep:** without `Receive in the background` a phone is reachable only while the app is open.
- **No `/dev/uinput`:** remote and gamepad say so and offer the command to copy, as today.
- **DRM services** such as Netflix cannot be cast. A site yt-dlp does not know gives a clear message.
- **TV without microphone or camera:** those choices are not shown.

## Limits of the platforms

- Android gives no app a system-wide network gamepad, so there it is Bluetooth only. Some phone makers
  switch the Bluetooth role off; the app says when that is so.
- Android has no virtual microphone or webcam: a phone can be one, but cannot use one.
- The virtual webcam reaches apps that use PipeWire. Others need the `v4l2loopback` module, which only
  the owner can install.
- An Android phone sends other apps' sound only from Android 10 on, after its own question, and not
  from apps that forbid it.

## Out of scope

- Windows, iOS and macOS; internet use without Tailscale; group chat; voice messages to listen to
  later; recording; DRM; subtitles; syncing folders; store publication.

## Affected layers

Wire protocol, trust storage, local HTTP API, Linux services and panel, web pages, Android app and
permissions, packaging, site, docs, rules, and a second repository: `/home/faycal/Documents/icm-template`.

## Acceptance

- Each slice's own command passes; then `04-verify` runs every suite of `icm/_rules/11-stack-adapters.md` once.
- The rules, both mascot packs and the feature catalog agree with the code (`check_icm.py`, `site.test.mjs`).
- By hand, by the owner after the push: the list in the final step of the master plan. Bluetooth,
  accessibility, microphones, cameras and TVs cannot be proven on this computer alone.
