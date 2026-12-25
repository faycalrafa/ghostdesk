# Specification — one account, one device list

Status: approved by the owner on 2026-12-25 ("go ahead with the plan and don't stop until you push it to main; no physical Android device testing").

## Goal

A device appears once, and there is one way to pair. Every device is given a username and a passkey. Devices with the same two pair
by themselves and may then do everything: files and remote control. Everybody else can send files or ask for remote control, and the
owner accepts or refuses each time.

## Requirements

1. **Setup at first start.** The panel and the app ask for a username and a passkey, once, also after this update. `Later` skips it.
   Until then a device belongs to nobody: it can share files and ask, and pairs with none. `ghostdesk account` does the same without a screen.
2. **Automatic pairing.** Devices with the same username and passkey that find each other, on one Wi-Fi, wired network or Tailscale,
   pair within 30 seconds without a question. Both say so, with `Remove`.
3. **Paired means everything.** Files start at once, both ways. A paired phone or computer opens a paired computer without a QR code,
   token or question. Phones cannot be controlled.
4. **Not paired.** Files wait for `Accept`, as today. For a computer there is also `Ask to connect`: its owner sees who asks and
   chooses `Allow` or `Refuse`. A permission is for one connection and ends with it.
5. **Listed once.** One row or card per device in the panel and the app, whatever it is doing and however it is reached (Wi-Fi,
   Tailscale, saved address, open session, running transfer). The open session of the screenshot is shown inside `Pixel 5`, with `Disconnect`.
6. **Grouped by username.** `My devices` first, then one group per other username, then devices without one.
7. **Requests name the person.** `Karim · Pixel 8 wants to send 3 files`, then `holiday.zip and 2 more · 24.1 MB` and the device code.
   For control: `Karim · Karim's laptop wants to control this computer`.
8. **Changing.** Username and passkey can be changed or removed in the settings. That unpairs every device of the old account.
9. **Removing a device** ends its trust, its permission and its open session at once. It does not pair by itself again; `Pair again` allows it.

## What goes away

- Pairing by comparing a number, and typing another device's passkey. The QR code and address stay for browsers and for devices
  that cannot be found nearby.
- Pairings made with 1.9. They were for files only and must not silently become remote control. Both devices ask for the account once and pair again.

## Safety

- A name or username proves nothing, since anybody can announce it. Trust belongs to the device's key, after proof of the passkey. A
  stranger with the owner's username is marked `Uses your username, but is not one of your devices`.
- The passkey is never sent, logged or stored. A device keeps a secret derived from username and passkey, readable by its owner only.
  Whoever copies that file can join the account.
- The exchange stays SRP: a false device gets one guess per attempt. Attempts in both directions share one limit: five failures in ten
  minutes pause automatic pairing, for ten minutes and then up to a day. A device that failed is not tried again until the account changes.
- The passkey now guards remote control, so a new one needs 8 to 64 characters, and easy ones are refused.
- A permission is a random token, sent over the encrypted connection, bound to that device and address, kept in memory only.
- Another person's computer never gets this phone's clipboard through the viewer.
- The QR token is never given to a device: refusing or removing one must not require a new QR code for the others.

## Edge cases

- Same username, other passkey: another person's device, with a hint in the list, as it may be a typing error.
- Both devices ask at the same moment; a third asks meanwhile; the app is closed during pairing; a wrong clock.
- `Paired devices only` hides the username too. Two such devices do not find each other: one has to be on `Everyone nearby` once.
- A device on 1.9 or older: files with Accept go on; pairing and `Ask to connect` say that it needs the newer version.
- Direct Network off: a permission opens the port for permitted devices only; the QR token is refused there. It closes with the last permission.
- The computer restarts: permissions are gone, and paired devices get a new one unasked.
- A saved computer from a QR code that is also nearby becomes one card. If it cannot be recognised, it stays under `Saved computers`.
- Nobody answers for 60 s, or the screen is locked: refused. Three refusals block the address for ten minutes, as for files.
- A damaged account file: no account, nobody trusted, the file is kept aside, and setup is offered again.

## Known limits, unchanged

- Tailscale: whoever is on the same tailnet can already open this computer's Tailscale address without a question. `Ask to connect`
  does not close that. Changing it would be its own request.
- On Wi-Fi the viewer page itself still travels over plain `http`, as with the QR code today. Screen and input are encrypted.

## Affected layers

- `linux/`, `android/`, docs, `site/`, version 1.10.0 (versionCode 13). This replaces the rule "Pairing is for files only".

## Out of scope

- Windows (no nearby sharing there yet), controlling a phone, an account on a server, syncing accounts, encrypting the viewer page.

## Acceptance

- Automated: automatic pairing in every combination of Linux and Android code, wrong passkey, false device, the shared limit, crossing
  requests, removal, account change, permission given, refused, expired, from another address and after removal, one row per device for
  every combination of session, transfer, Tailscale and saved address, 1.9 messages, damaged files.
- By hand, Pixel 5 and this computer: set both up, see them pair, connect without QR, see one row on each, send a file each way, remove
  and pair again; then a different username on the phone: send with Accept, `Ask to connect` refused and allowed.
- A security review of the diff before release, inside `04-verify`.
