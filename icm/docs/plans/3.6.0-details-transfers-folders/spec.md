# Specification — Connection details, honest buttons, transfers that pause, clear folders, a quicker phone screen

- Status: draft, waits for 3.5.0 (`relay-for-everything`). Approve it when that run is archived; then move these files to `icm/specs/`.

## Goal

The owner can see how each device is connected, is never offered what cannot work, can stop and continue large files over days and restarts, understands the Folders page at first sight, and sees a phone's screen as smoothly as a computer's.

## Facts found (code and measurements, 2026-12-29)

- **F1** Android: a long press on a device opens the same sheet as its three dots (`DeviceCard.kt`, `cardClicks`); a friend's row (`PersonCard.kt`) has no long press. The address, port, kind and passer-on of each route are in `NearbyRoute`; no screen shows them.
- **F2** Since 3.5.0 (R22 to R25) phones and computers use the same servers, and every service can run through a relay, over UDP or port 443. The way of each link and the state of the relay are in `services.net` on a computer and in `MasterState` and `NetRelay` on a phone.
- **F3** Only messages go through when a device is away, or when it answers but neither a direct way, a node nor a relay connects the two (no server reachable, a private server, or the month used up). Such a device has no route, so the app lists it as offline and still offers every action, and says nothing about the reason.
- **F4** Whether the other phone has Lightsout switched on under Accessibility is said only in the answer to an opened `remote` channel (`"point"`). Nothing tells it before.
- **F5** `View screen` (one picture) and all control of a phone need that switch. `See live` does not: Android asks the other owner for video itself.
- **F6** Chat downloads resume and show their speed since 3.4.0 (R20), while the app runs; after a restart they are gone. `Stop` throws the part away. The sender sees no progress. `Send files` between devices and downloads from folders start at zero after a cut, and show no speed.
- **F7** There is no list of past transfers.
- **F8** The Folders page has the parts `Shared by me` and `From my devices`; the second lists every own device and friend, also those that share nothing. The phone's own files cannot be looked at.
- **F9** Android 11 and newer show an app the whole storage only with "All files access", which the owner switches on in Android's settings. The app is not in the Play Store, so nothing forbids asking for it.
- **F10** The Pixel 5 is **not** the limit: its own recorder captured and encoded a moving screen at 56–60 pictures a second, at 592×1280 and at the full 1080×2340 (display at 60 Hz). Its H.264 hardware encoder is rated 85–151 pictures a second at 1280×720 and 50–90 at 1920×1080, and our WebRTC library picks a hardware encoder on Android 10 and newer.
- **F11** What the app does to the picture: longest side 1280 (`captureSize`), less than a third of the Pixel's points; at most 8 Mbit/s on the LAN, 3 elsewhere; an own phone starts with accessibility pictures, under 3 a second, until Android's prompt is accepted; the Android viewer is never given its numbers or the `slow` note (`LiveScreen` leaves `fps`, `ms`, `slow` at their defaults).
- **F12** For a friend, each movement of the finger first reads all windows of the phone (`RemoteAccessibilityService.guarded()`: `clearCache()`, then every window's tree). The cost is not measured.
- **F13** Not measured: pictures a second, delay and lost pictures of a real live screen, because it needs the owner's tap on Android's prompt.
- **F14** `test_sync` failed once in CI (`test_away`, line 226) and passed 30 of 30 here under load. Cause not known.

## Requirements

### Connection details
1. A long press on a device card opens the page `Connection` of that device; the three dots still open the options. A long press on a friend opens it for their device in reach, else for the first one. The options sheet also has a row `Connection`, for everyone who does not find the long press.
2. The page shows, for a device in reach: the way in words, the address and port of the other side, this side's address, the device that passes on with its code, the time an answer takes, since when, and every other known way.
3. On both apps it also shows the server in use (id, region, address, or `None`), the relay that carries this device, if one does, with `UDP` or `port 443`, this month's use when the server is one's own, and, while a call or live screen runs, how its sound and pictures go: `Direct`, or `Through a relay` with the relay's address.
4. For a device not in reach it says so, what still works, and how messages go: waiting, through a node, or through how many open Nostr relays.
5. The three dots of a chat have `Info`: the same facts for the person's devices, and how the messages of this chat go now.
6. Addresses are shown on this device only. They are not logged and not sent. `Copy` puts the text into the clipboard.

### What cannot be used
7. An action that cannot work now is dimmed, stays in its place and can be focused. A tap says why in a toast, in one short sentence, and does nothing else.
8. Reasons, the first that applies: the other device answers but no relay is available; the server's month is used up; away; only Bluetooth for what needs more; the other app is too old; the other phone has no Accessibility for Lightsout (`Control`, `Remote`, `View screen`); a screen is shared already.
9. `See live` stays usable without Accessibility (F5).
10. The other device is asked what it can do when its sheet, page or chat opens, and again after 60 s. Only own devices and friends get an answer. A device before 3.6 does not answer: then nothing is dimmed for this reason.

### Transfers
11. Every running transfer shows its speed, on both sides: chat files, `Send files`, folder downloads and uploads.
12. A chat download and a `Send files` transfer can be paused and continued by either side, go on by themselves after a cut, and survive a restart of the app and of the device. Folder transfers show speed and can be cancelled; a cancelled or cut one can be started again from the history.
13. A part is kept for 7 days without progress, then removed. A file that changed meanwhile starts again, and says so.
14. The page `Transfers` lists what runs, waits, is paused and is over, newest first, with name, person, size, speed and time; actions `Pause`, `Continue`, `Cancel`, `Try again`, `Open`, `Remove from list`. 200 entries at most; `Clear finished`. It is reached from the Devices bar and from a running transfer.

### Folders
15. The page has two parts: `My files` and `Shared with me`. `My files` shows the phone's folders and files, can go into them, and offers `Send` for files and `Share folder` for folders. A folder that is shared has a mark and says with how many devices.
16. Without "All files access" `My files` explains in two sentences what it is for and offers `Show my files`; shared folders and `Choose a folder` work without it.
17. `Shared with me` lists only devices and people that share a folder, with the folder names. One seen before and now away stays, dimmed as `Offline`. One that stops sharing goes.
18. The computer's Folders page uses the same words and the same rule; its `My files` stays the system's file chooser.

### The phone's screen
19. The viewer on both apps shows pictures a second and delay, and says when it only gets slow pictures and what ends that.
20. On the LAN a Pixel 5 that scrolls for 30 s gives at least 50 pictures a second in the middle and never under 25 for 2 s together, with the longest side at 1920, and at most 120 ms from a tap to its picture. Measured with the owner before and after.

## Edge cases

- A device with an older app: no `can`, no `tid`; everything works as in 3.5.
- The way changes while the page is open: it follows within 3 s.
- Two sides pause at once: both must continue; each side shows who paused.
- The part was removed by Android or the owner: start at zero, with the words `Started again`.
- No space: paused with the reason; `Try again` after space was made.
- `Send files` to somebody who must agree: asked once; continuing the same transfer does not ask again.
- "All files access" taken away while the page is open: the page returns to its explanation; shared folders chosen by path become `Not available any more`.
- Private folders of this app and `Android/data`, `Android/obb` are never shown or shared.

## Out of scope

- Anything about the relay itself: it is built in 3.5.0. This run only shows its state.
- Resuming folder transfers; renaming or deleting in `My files`; Windows.

## Acceptance

- The checks of every slice; `fetch-e2e` with the new stories; the measurement of requirement 20 with the owner; the walk through both apps in the final step.

## Two points to confirm

1. `My files` needs Android's "All files access". It is asked for only on that page.
2. `See live` is not dimmed when the friend has no Accessibility, because viewing works without it. Only `Control`, `Remote` and `View screen` are.
