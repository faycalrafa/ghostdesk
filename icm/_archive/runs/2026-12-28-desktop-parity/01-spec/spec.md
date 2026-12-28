# Specification — The desktop does what the phone does

Status: approved 2026-12-28 by faycal

Input: `icm/specs/01-spec/input/request.md`

## Goal

The desktop app offers what the phone app offers, stays on the host's version by itself, and both reach people over the Internet from the first start. An own phone is controlled from the desktop with one click and no question; a friend's phone after the friend's yes. Every card says which way a device is reached. People have a picture, and one pasteable code (or a picture of its QR code) finds them. A phone can hand a remote control link to somebody who only has a browser.

## Findings

- F1 — **Why "call" opens a walkie-talkie.** Calls exist on the desktop since 3.1.0 (`Thread.tsx`, `callStart`). The owner's computer runs two versions at once: the host is 3.1.2, updated by itself into `~/.local/share/ghostdesk/ota/v3.1.2/`, but the desktop app is still 3.0.1 from its `.deb`. In 3.0.1 that button is `Talk live` and calls `walkieDirect`. The updater carries only the host, web files and icons (`release.yml`: "never from ghostdesk-desktop_*.deb"), so every update leaves the desktop app behind.
- F2 — "Over the internet" is on the desktop already (`Settings -> Over the internet`, 3.1.0); it was not visible because of F1. It is off by default on both.
- F3 — "Let browsers in with a link" is on by default only when Tailscale is not installed (`tr_settings_resolve_direct_enabled`). The phone has no such link.
- F4 — "See and control" of an own phone exists on its device page (3.1.0), but the phone shows a notification and then Android's own question for the screen.
- F5 — Android gives no app the video of the screen without its own question, for each session. Two lawful ways around it: pictures through the accessibility service, which the owner switched on (up to about 3 a second), and the app operation `PROJECT_MEDIA`, which the owner can allow once with `adb` and after which Android does not ask.
- F6 — The host knows the way to each device (`lan`, `direct`, `tailnet`, `reach`, `bluetooth`) but tells the window only `bluetooth` and `direct`; Android's `hubBadge` leaves out the local network and Tailscale.
- F7 — A person card (C12) must have exactly six fields, or older versions refuse it: a picture cannot go into it.
- F8 — `shared/MiniQr` holds at most 271 bytes, so the code must be a compact binary form without a signature. That is safe: every connection still proves the device id by its TLS key.

## Requirements

### One version
1. An update of the host brings the desktop app of the same version, without `sudo`. When both differ, a line on every page says so, with the one action that ends it.

### Parity
2. The desktop has `Call` on a friend's row and page. The phone gets `Call` on the friend's sheet, where it is missing too.
3. The desktop can add somebody from a picture of a QR code, from the clipboard, or from pasted text. (Scanning with a webcam: out of scope.)

### Defaults
4. `Let browsers in with a link` is on by default on computers, also with Tailscale. While the owner has not chosen it, only private and Tailscale addresses are let in.
5. `Reach me over the internet` is on by default on computers and phones. A stored "off" on a computer stays. An Android settings file does not record an "off" (it equals the old default), so every phone becomes on once; a card says so with `Turn off`.

### Control
6. The row of an own phone and an own computer has `Control`. For an own phone it opens at once without any touch there, when its accessibility service is on, `My devices need no yes` is on (default) and it is unlocked. Without `PROJECT_MEDIA` the picture is slow, and a notification on the phone offers smooth video.
7. While controlled, the phone always shows a notification with `Stop`.
8. A friend's phone can be asked for from its page: the friend sees who asks, and says yes or no, then Android asks. Nothing is shown before. A friend's computer and control in a call stay as they are: the friend is asked.

### Ways
9. Each row, card and page says one of: `Local network`, `Tailscale`, `Internet`, `Through <name>`, `Behind the router`, `Bluetooth`, `Direct Wi-Fi`. The foot of the device list says which ways are on for this device.

### Person
10. A person sets, changes and removes a picture on the phone or the desktop. Own devices and friends get it; strangers see the letter.
11. `Copy my code` gives one text with username, device name, device id, up to 6 addresses (local, Tailscale, public) and up to 2 nodes. Pasting it, opening it as a link or loading its QR picture finds the device and offers `Add as a friend`. It holds no secret and gives no access. Old addresses do not matter: then the search by username and code runs.
12. The phone reads a QR code from a picture in the gallery, from Android's Share menu and from the clipboard, for this code and for the present ones.

### Clipboard
13. A device's row has a `Paste to clipboard` icon: what is in this device's clipboard (text, or a picture) goes into the other one's. Own devices only.

### Browser link of the phone
14. `Share a control link` on the phone makes a link that opens in any current browser with nothing installed, over the Internet or in the same network. The phone's owner says yes to each browser. One browser at a time. The link ends after 10 min unused, or with `Stop`.
15. The browser sees the screen, and taps, types and presses Back, Home and Recents like a friend: never inside Lightsout itself, never on a locked phone.

## Edge cases

- Own phone locked → "Unlock <name> first." Accessibility off → as today: the phone asks. Peer older than 3.2 → present behaviour, or "Update Lightsout on <name>."
- No account: `internet` on does nothing until a username and passkey exist (as today).
- `who` = `nobody`: no code can be made: "This device is hidden, so a code cannot reach it."
- Own code pasted, code of an own device, of a friend, damaged or cut code, a text that is none.
- Picture above 10 MB, not a picture, with a location inside: made anew at 256 × 256 without metadata.
- Clipboard empty, above the limit, over Bluetooth (text only).
- Link opened twice, reused after the end, opened without WebRTC, both behind routers that change ports: "No direct way to this phone." There is no TURN server.

## Conflicts with rules (approving this spec changes them)

- `icm/_rules/05-security-and-secrets.md` §8 says "Off by default". Requirement 5 reverses it. Effect: with an account set, a fresh install announces its sealed addresses to the BitTorrent DHT and talks to STUN servers and Nostr relays without being asked. The first start says so in one sentence.
- `icm/_rules/11-stack-adapters.md`: "Direct mode" is on by default (requirement 4).

## Affected layers

`linux/` (settings, services, nearby, net), `desktop/`, `android/`, `site/` (the browser page), `.github/workflows/release.yml`, `icm/docs`. No change to `windows/`, `web/`, `tailrtc/`.

## Out of scope

- Group calls, TURN servers, iOS, Windows; a control link for a computer over the Internet (the present link stays for the local network and Tailscale).
- Opening Android's question by a simulated tap: it would defeat a protection.
- Joining an account on a computer by a `k=d` code.
- Removing the walkie-talkie: channels stay under `Chats -> Channels`.

## Acceptance

- All commands of the last slice pass, `reach-e2e` and `net-e2e` included.
- By hand on the owner's computer, Pixel 5 and OnePlus 8T: call from a friend's row; control of the own phone without a touch; a friend's phone after a yes; each way shown once; a code sent as a picture and loaded; a control link opened in Firefox and Chrome on another network; the desktop app follows an update.
