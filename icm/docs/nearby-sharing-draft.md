# Draft requirements — nearby devices and direct sharing

Status: direction approved by the owner on 2026-12-24. Step 1 was built
in v1.7.0, step 2 in v1.8.0 and step 3 for 1.9.0; see the "as built" sections for where they differ. The rest of this page describes the whole goal.

## Goal

GhostDesk devices on the same Wi-Fi or tailnet find each other without setup. Either side can start
pairing, and any device can send files to any other: straight away when trusted, or after the
receiver accepts when not. Example: send a file to a relative's computer without pairing with it.

## What exists today (read from the code, 2026-12-24)

| Area | Today | Gap |
|---|---|---|
| Finding on Wi-Fi | Hosts announce `_ghostdesk._tcp.local` while Direct Network or Tailscale access is on | Nothing listens: neither the hosts nor the app looks for others |
| Finding on Tailscale | A Linux host probes its online tailnet computers and lists the GhostDesk ones | Phones are skipped; the app cannot list a tailnet |
| Pairing | The phone scans a QR code or types an address; that grants remote control | Cannot start from the computer; no trust without control |
| Phone → computer | Share Sheet and Hub send to a saved computer, with progress and cancel | Needs pairing first |
| Computer → phone | Only through an open viewer session | The phone has nothing that receives |
| Computer → computer | Drop onto an open viewer | No drop on a device, no accept prompt |
| Encryption | Tailscale is encrypted; Direct Network is plain `http` | Files between strangers need encryption |

## Requirements

1. **Nearby list.** The desktop panel and the app show GhostDesk devices on the same network, with
   name, type and whether they are trusted. Devices appear and disappear by themselves.
2. **Tailscale.** Computers find computers and phones by asking each online tailnet device. A phone
   learns of computers that contact it, and from its paired computers.
3. **Pair from either side.** Both screens show the same short code and the other side confirms.
   Superseded by the account below; QR codes are gone in 2.0.0.
4. **Two separate permissions.** "Send files without asking" and "Control this computer" are
   granted separately. Trusting a device for files never lets it see or control a screen.
5. **Send by drop.** On a computer, dropping files on a device in the panel sends them to it.
6. **Send from the phone.** Android's Share menu and the app list nearby devices, not only saved ones.
7. **Trusted:** the transfer starts at once, and the receiver sees who is sending.
8. **Not trusted:** the receiver sees the sender's name, file names, count and total size, and
   chooses Accept or Refuse. No file content moves before Accept. No answer in 60 s means refused.
9. **Progress** and Cancel on both sides, then a result that opens the received file or its folder.
10. **App closed.** With "Receive in background" on, prompts and transfers arrive as notifications
    while the panel or app is closed. On Android this needs a permanent small notification.
11. **Visibility setting:** everyone nearby, trusted devices only, or hidden.

## Safety

- Every transfer is encrypted, and each device has its own lasting key. A device that reuses a
  known name with a different key is shown as a new, untrusted device.
- An unpaired sender can only announce itself and ask to send. Requests are rate-limited, with one
  open prompt per sender and a "Block" choice.
- Files go to Downloads under a cleaned name, never overwrite, and are never opened automatically.
- Free space and declared size are enforced; a partial file is removed after a cancel or failure.
- Trust can be removed at any time, on either side.

## Edge cases

- Guest or office Wi-Fi that blocks devices from seeing each other: say so, and offer a link or address.
- Two devices with the same name, a device on both networks (listed once), a changed address.
- Phone asleep or network lost mid-transfer: report the failure and allow a retry.
- An older GhostDesk version: listed only if it can receive; existing pairing keeps working.
- Different Tailscale accounts: devices are found only if the two tailnets share them.

## Delivery order

1. Linux and Android: nearby list on Wi-Fi, encrypted send with accept/refuse, receiving on Android.
2. 1.8.0: Tailscale discovery including phones, and the file manager menu.
3. 1.9.0: pairing from either side with a number or a passkey the owner of a device chooses, for files only.
4. Next: a drop target on the desktop itself, and the Windows host and panel.

Each step is its own spec, plan and release.

## Step 1 as built

[`features.md`](features.md) describes what it does and its limits. It differs from the requirements above:

- Only devices on the same Wi-Fi or wired network are accepted. Step 2 added Tailscale.
- Nobody was trusted, so requirements 3, 4 and 7 waited for step 3 and every request asked. Only sending from
  the phone to a computer saved in the app starts at once, as before.
- Visibility was on or off, without "trusted devices only", until step 3.
- There is no "Block" choice. Three refusals or timeouts in ten minutes block an address for ten minutes.
- Devices are told apart by a device code of 16 digits, made from the device's key. A device that reuses a
  name with another key shows another code, without a warning.

## Step 2 as built

- Phones find only their saved computers, and devices that contact them: Android gives apps no list of a tailnet.
- Other people's devices on the tailnet are found too and can ask. Being on the same tailnet gives no trust.
- Not in the requirements above: right-clicking files in Dolphin, GNOME Files or Nemo offers `Send to GhostDesk`.
  GNOME Files and Nemo were tested only through their script files, not in the real programs.

## Step 3 as built

- Two ways to pair: both owners compare a six-digit number and confirm it, or one types the passkey that the other device's
  owner set. The device code still tells devices apart; pairing trusts the key behind it.
- Pairing is only the first permission of requirement 4. Remote control keeps its own pairing by QR code and cannot be granted here.
- A device that uses a paired device's name with another key is a stranger, without a warning. A reinstalled app has to pair again.
- Removing a device ends its trust on this device only. There is still no "Block"; `Paired devices only` keeps strangers out.
- Not tried between real devices yet.

## One account (1.10.0)

- One username and passkey per owner; devices with the same pair by themselves. This replaces both ways of step 3.
- Pairing now covers files and remote control. The rule that pairing is for files only no longer holds.
- Others ask each time: `Accept` for files, `Allow` for control.

## Together (2.0.0)

- Friends, and services on the same connection: chat, remote control, walkie-talkie, shared folders, speaker, microphone,
  webcam and casting. Who is let in is in [`nearby-services.md`](nearby-services.md).
- First steps for the owner: install on both devices, set the same username and passkey (or ask to be friends), then open
  a device in the panel (`⋯`) or in the app.
- QR codes are removed on Linux and Android; a computer can be added by its link.
- Next: devices without a shared network ([`no-network-plan.md`](no-network-plan.md)).

## Out of scope

- Sending over the open Internet without Tailscale, or through any relay server.
- iPhone, macOS and browser-only devices as receivers; folder sync; clipboard or text sharing.
- Dropping a file on a phone outside GhostDesk's own window, such as on the desktop background.

## Decision

Since 1.10.0, on the owner's request of 2026-12-25, pairing trusts a device for files and remote control, and it follows
from the shared username and passkey. Everyone else is asked each time. Until 1.9 pairing was for files only.

## Acceptance

- Tests cover prompt, refuse, timeout, cancel, name cleaning, size limits, changed keys and limits.
- By hand: Pixel 5 ↔ this computer both ways, trusted and not, with the app closed; and one send to a
  second person's unpaired device.
