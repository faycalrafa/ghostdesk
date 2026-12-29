# Specification — Steady downloads, live screens without a call, a host that stops

- Status: auto-approved 2026-12-29 (auto-proceed)
- Release: 3.4.0 (`lightsout-relay` stays 0.2.0)

## Goal

A large file in a chat arrives on a slow link without restarting and without holding up the chat. Seeing or controlling a screen is a thing of its own, not a call, is quick, and lets the owner choose what is shown. The Linux host no longer breaks the computer's Bluetooth and always stops within seconds.

## What was found

Measured with two built 3.3.0 hosts in an offline container with `tc netem`; phone facts read from the Pixel 5 over adb; host facts from the journals of this computer.

| # | Fact | Evidence |
|---|---|---|
| F1 | The host hangs on stop because its Bluetooth thread waits for a `bluetoothd` that never answers. | Stack traces of three test hosts: `tr_nearby_stop` waits, `bz_main` is in `sd_bus_call` (25 s each, up to four in a row). |
| F2 | `bluetoothd` is stuck because Lightsout crashed the kernel's Bluetooth: `kernel BUG at net/core/skbuff.c:2658`, process `ghostdesk`, in `l2cap_ertm_send`. | Kernel log of 26, 28 and 29 December. Both long stops came after one of these crashes. |
| F3 | The dialling socket (`tr_ble_connect`) is never bound to an LE address, so the kernel leaves it in ERTM mode (`BT_MODE` = 1), which has no room for the 2 checksum bytes on an LE link. | `BT_MODE` read from such a socket on this computer; the crash is an `skb_put` of 2 bytes. That binding first gives mode 3 is known from the kernel's code, not tried here. |
| F4 | The Bluetooth advertisement never registers: every 25 s `Invalid Parameters`. It is 49 bytes; 31 fit. The registering call also blocks the thread that BlueZ must ask. | Journal of `bluetooth.service`; `adv_vtable` in `tr_ble_bluez.c`. |
| F5 | A download on a slow link starts again from zero and never ends. The holder waits 30 s after its last `send`, then closes with up to 1 MiB still queued. Nothing is resumed. | 256 kbit/s, 2 MiB: back to 0 after 1.25 MiB, never done. |
| F6 | One packet is 256 KiB, so on a very slow link nothing is seen for long, and nothing arrives. | 128 kbit/s: 0 bytes after 68 s. |
| F7 | A download fills every buffer on the way, and messages wait behind it. | Delay of a message: 1 s at 8 Mbit/s, 2 to 3 s with 1 % loss, 5 to 6 s at 2 Mbit/s, up to 11 s at 256 kbit/s. On a LAN 200 MiB took 2.8 s. |
| F8 | Over the Internet 1 % loss costs more than half of the speed. | 8 Mbit/s: 0.82 MB/s without loss, 0.36 MB/s with it. |
| F9 | A download stays at "Waiting" for long, or for as long as was looked, when the sender reached the reader first: the reader's list has the sender as offline, and nobody looks for it. | Internet story: chat works at once; the fetch had not started after 68 s in three runs, and started after 31 s in a fourth. |
| F10 | The friend's crashes: 3.1.2 kept a stale JNI reference on its Internet thread. Fixed in 3.2.0 (`109becc`). | The Pixel crashed five times that way on 28 December, 18:32 to 18:42; the 107 MB file was sent at 18:50. **That the friend's phone had the same crash is likely, not proven**: its logs are not here. |
| F11 | Seeing or controlling a phone is a call in mode `screen`: same state, same page, "You are in a call already". | `CallHub`, `gd_call`, `useCall`. |
| F12 | An own phone is shown by accessibility screenshots, one every 350 ms (under 3 a second), unless Android's `PROJECT_MEDIA` is allowed. On the Pixel 5 it is `ignore`. | `PictureShare`, `appops get`. |
| F13 | Video is sent with WebRTC's defaults: slow start, sharpness before pace, the viewer's jitter buffer. | No bitrate, degradation or delay setting anywhere in `call/`. The effect was not measured. |
| F14 | On the desktop only whole screens are offered (`types: ['screen']`) and the first one is taken where no system dialog asks. A friend's computer cannot be seen live at all (`unpaired`). | `window.ts`, `gd_call_serve.c`. |

## Requirements

### Downloads
1. A download that is cut goes on where it stopped, for as long as both apps run and the file is unchanged. It never goes back to 0 while its sender is new enough.
2. At 256 kbit/s a 2 MiB file arrives complete; at 128 kbit/s the first progress is seen within 5 s.
3. During a download a message to the same person arrives within 2 s at 2 Mbit/s and more, and within 4 s at 256 kbit/s.
4. With 8 Mbit/s and 1 % loss a download over the Internet reaches at least 0.6 MB/s; without loss at least 0.8 MB/s; on a LAN at least 50 MB/s between two computers.
5. A sender who is not in the list is looked for (knock, every 30 s) while a download waits, the first time at once: it begins within 20 s. A failed try is repeated after 2, 4, 8 … 60 s, not at each change of the device list.
6. The row says what happens: bytes and speed while it runs, `Waiting for {name}'s device`, or why it failed. It moves at least once a second.
7. No file is written while the chat's lock is held.
8. Deleting the message on the sender's side ends the download with "missing", as today.

### Seeing and controlling a screen
9. It is no call: no ringing page, no call timer, no `End call`, no call line in the chat, no microphone. Its page is titled `{name}'s screen` and ends with `Stop`.
10. One call and one live screen can run at the same time, also with the same person. A second live screen is refused with `busy`.
11. `See live` and `Control` open the same page. `See live` starts with control off; a switch `Control` on the page asks for it.
12. The owner is asked once. After the yes they choose what is shown:
    - Computer: `Whole screen` or `One window`. Where the desktop has its own picker (Wayland) that one follows; on X11 the app shows the list with small pictures.
    - Phone: Android's own question; with view only on Android 14 or newer it offers one app or the whole screen.
    - With control asked for, only the whole screen can be shared, and the question says so.
13. A friend's computer can be asked to be seen live, with the same question.
14. An own device is let in without a question, as today: a computer shows its whole screen.
15. An own unlocked phone asks for video at once and shows pictures until its owner answers. The viewer's page says `Slow pictures until {name} allows video`.
16. On a LAN a moving screen of a Pixel 5 is shown with at least 25 pictures a second, and the page shows the pictures a second and the delay.

### The host
17. Lightsout never writes to a Bluetooth socket that is not in LE flow-control mode.
18. No call to BlueZ blocks for more than 3 s; an advertisement that fails is tried again after 30 s, then 2, 10 and 30 min.
19. The advertisement fits in 31 bytes.
20. The host ends within 10 s of `SIGTERM`. If it does not, it logs the step it is in and leaves.

## Edge cases

- Old peers: a holder without R20 sends from 0 with its large packets, and the reader takes it; a reader without R20 gets the old way, but the holder waits for as long as bytes still leave. A device without R21 is asked as in 3.3 and shown on the new page.
- The file changed or its message was deleted between two tries: `missing`, and the part is removed.
- No space, storage gone, app closed: as today; a part file does not survive a restart of the app.
- Both sides look at each other's screen: `busy` for the second.
- A call shares the phone's screen already: a live request gets `busy` (Android gives one projection).
- The phone is locked: `locked`, as today. The owner refuses Android's question: an own phone goes on with pictures, a friend's ends with `declined`.
- The shared window closes: sharing ends, the page says so.
- Bluetooth off, absent, or `bluetoothd` stuck: nearby works without it, and stopping is quick.
- A kernel without `BT_MODE` for this socket (`ENOPROTOOPT`): binding alone must do; the connection is used.

## Out of scope

- One browser tab: an app outside the browser can share a window, not a tab. The question therefore says `One window`.
- Control of a single window (input needs the whole screen's coordinates).
- Clicking Android's own question for the user. Allowing it for good stays a command that the owner runs (`appops`), and the settings show it.
- Group calls, recording, sound of a live screen, hashes for large files, a master server.

## Affected layers

`linux/` (nearby, services, main, unit file), `shared/reach/`, `android/`, `desktop/`, contracts R20 and R21 in `icm/docs/reach.md`, `site/`, `.blocks/`. No change to `relay/`, `windows/` or stored formats.

## Acceptance

- `python3 .blocks/fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli` → `"ok": true` with the numbers of requirements 1 to 5.
- All unit tests, `nearby-e2e`, `reach-e2e`, `net-e2e`, `relay-e2e` green.
- By hand, after one restart of this computer (its Bluetooth is dead until then): Bluetooth stays alive for a day with the Pixel near (`journalctl -k | grep -c 'kernel BUG'` → 0); `systemctl --user restart app-ghostdesk` ends within 10 s.
- By hand with the Pixel 5: see live, control, a call at the same time, one app shared, the numbers of requirement 16.

## To confirm with the approval

1. "The same as remote control, only with control off" is read as requirement 11: one page, one question, a switch for control.
2. Control needs the whole screen (requirement 12).
