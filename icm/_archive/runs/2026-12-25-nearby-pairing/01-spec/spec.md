# Specification — pairing for nearby sharing

Status: approved by the owner on 2026-12-25 ("finish all the rest of the options and yes do finish the release")

## Goal

Two devices are paired once, from either one. After that they send files to each other without asking.

## Requirements

1. **Pair from either side.** Every device in the panel, the app and `ghostdesk nearby` offers `Pair`. Linux and Android, in every
   combination, over Wi-Fi or Tailscale.
2. **Compare a number.** Both screens show the same six digits. Each owner confirms that they match. Paired only when both did.
3. **Own passkey.** An owner can set, change and remove a passkey of 6 to 64 characters. Someone who types it on their device is paired at
   once, with a notification and `Remove` on the owner's device. Without a passkey only the number works.
4. **Direct transfers.** Files from a paired device start at once and are announced with name, progress and `Cancel`. Space, limits and
   cleaning of names stay as they are. Everybody else still asks.
5. **Paired devices are shown.** `Paired` in the panel, the app, the command line, the share list and the file manager menu, before the
   others. A list of all paired devices, also absent ones, allows removing each.
6. **Who can reach this device.** `Everyone nearby`, `Paired devices only` or `Nobody` replaces the visibility switch. Today's setting is kept.
7. **Removing.** Removing a device ends its trust at once on this device. The other one is asked again or has to pair again.

## Safety

- Pairing is for files only. It never gives a token, screen, input or any `/api` access. Remote control stays with the QR code.
- Trust belongs to the device's key, never its name or address. The key is checked by the encrypted connection.
- The passkey is never sent, logged or stored. The owner's device keeps only a verifier; a passive or active listener gets one guess per
  attempt. Five wrong attempts in ten minutes, over all devices, pause pairing by passkey for ten minutes.
- The number resists someone in the middle: neither side can choose its part after seeing the other's.
- Nothing is paired after a timeout (60 s), a refusal, a lost connection or a one-sided confirmation. Both sides may differ only when the
  connection breaks at the very last message; then the one that did not finish simply asks again.
- Hidden devices take no pairing. In `Paired devices only`, others can neither ask to send nor to pair, and get no name in answer to a hello.

## Edge cases

- A device on 1.8 or older: `Pair` says that it needs the newer version. Transfers with Accept go on.
- Both owners press `Pair` at the same time; a device already paired; two requests at once; the app closed during pairing.
- A reinstalled app has a new key and is a new device. The old entry stays until removed.
- A damaged file of paired devices: nobody is trusted, the file is kept aside, and nothing else fails.
- At most 64 paired devices.

## Affected layers

- `linux/`, `android/`, docs, `site/`, version 1.9.0 (versionCode 12). No change to `web/`, `windows/` or remote control.

## Out of scope

- Windows and a drop target on the desktop itself (next step); starting remote control through pairing; blocking a single device, as a new
  key would undo it: `Paired devices only` is the answer to that.

## Acceptance

- Automated: both methods both ways and between the Linux and the Android code, shared test vectors, a relay in the middle, wrong passkeys and the
  pause, timeouts, one-sided confirmation, removal, damaged files, old versions, direct transfers, the three settings.
- By hand between the Pixel 5 and this computer: each method once from each side, a direct file each way, removal.
- An independent security review before release.
