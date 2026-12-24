# Specification — nearby sharing, step 1: Wi-Fi, Linux and Android

Status: auto-approved 2026-12-24 (auto-proceed). The later steps are in
`icm/docs/nearby-sharing-draft.md`.

## Goal

Devices running GhostDesk on the same Wi-Fi find each other without setup, and any of them can send
files to any other. The receiver sees who is sending and what, and nothing is transferred until
they accept. Neither side has to be paired.

## Requirements

1. **Nearby list.** The desktop panel and the app list other devices by name and type. A new device
   appears within 5 s while both are awake; one that left disappears within 90 s.
2. **Send from a computer.** Dropping one or more files on a device in the panel sends them. The
   command line can list devices and send too, for keyboards and headless machines.
3. **Send from the phone.** Android's Share menu and the app's list offer nearby devices.
4. **Ask first.** The receiver sees the sender's name and device code, the file names, count and total
   size, with Accept and Refuse. No file content moves before Accept. No answer in 60 s is a refusal.
5. **Progress and cancel** on both sides, then a clear result. The receiver can open the folder.
6. **Works in the background.** On the computer whenever the GhostDesk host runs, even with the panel
   closed. On the phone when "Receive in the background" is on, which shows a small permanent
   notification; otherwise while the app is open.
7. **Can be hidden.** One switch per device stops announcing and refuses requests. The computer
   starts visible; the phone is visible while the app is open.
8. **Paired devices keep working.** Sending to a saved computer still starts at once, as today.
   Files from a computer to a phone always ask in this step; trust comes with pairing in step 2.
9. **No new power.** Receiving a request or accepting files never gives access to the screen, input,
   clipboard or any existing GhostDesk route.

10. **Resolution and refresh rate menus** (added by the owner, separate from sharing). Wherever quality is
    chosen, two drop-down menus replace the fixed choices: resolution 360p, 480p, 720p, 1080p or Native
    (full desktop, kept from today), and refresh rate 30 fps, 60 fps or Auto (max). 30 and 60 are held exactly on
    Linux hosts at every resolution; Auto uses the highest rate both sides support, as Native does today.
    Data Saver stays, as a switch. Changes apply live, and saved choices carry over.

## Safety

- Each device has its own lasting key. The connection is encrypted with TLS, and both sides must
  prove their key. The device code shown on both screens comes from that key
  alone, and the prompt shows it before any name the sender chose. Whatever looks like a device code inside
  a name is replaced by `…`.
- A name proves nothing: anyone on the network can call themselves "Living room PC". Before pairing
  exists, comparing the device code is the only proof, and the prompt shows it for that reason.
- Only devices on the same Wi-Fi or Ethernet network may connect: the address must be private or link-local
  and inside a subnet of one of this device's own interfaces. VPNs, Tailscale included, are a later step.
  On Linux an interface counts if it is hardware, or a bridge or bond that holds some.
- A hidden device has no open port. A goodbye or new address in another device's name counts only once its listed
  address is silent (Linux).
- One waiting request per device and per address, three in all. One address may hold 3 of the 8
  connections and 8 of the 64 places in the device list. After three refusals or timeouts within ten
  minutes, that address is refused without asking for ten minutes.
- Names are cleaned, nothing is overwritten or opened automatically, and names from other devices are
  shown as plain text. Limits: 256 files per request and 64 KiB of file list.
- Free space is checked before accepting; more or fewer bytes than announced is a failure.
- After a failure or cancel the unfinished file is removed. Files already complete are kept.
- Sending from the computer can be started only by its own user, never by a remote viewer.

## Edge cases

- Network that blocks devices from seeing each other: the list says "No devices found on this
  network" with a hint about guest Wi-Fi.
- Two devices with one name: both listed, told apart by device code.
- Address change, Wi-Fi off, sleep: the device leaves the list and returns by itself.
- Empty files work. Folders, links and unreadable files are rejected before anything is sent.
- Receiver is full, hidden, busy or too old: the sender sees which.
- Connection lost: both sides show a failure within 30 s, and the sender can send again.
- Panel closed and no notification service on the computer: the request waits for the panel or the
  command line, then times out.
- Two GhostDesk users on one computer, or port 7445 taken: another free port is used.
- Older GhostDesk versions do not appear in the nearby list and are otherwise unaffected.

## Affected layers

- `linux/`: discovery, a new encrypted listener, local routes, notifications, panel, command line.
- `android/`: discovery, listener, background service, storage, Hub, Share menu, settings; new APK.
- Docs and release: feature catalog, roadmap, `site/`, stack facts (port 7445), version increment.
- `web/`, `windows/`, `tailrtc/`: no change.

## Out of scope (later steps)

- Pairing from either side, trusted devices, blocking one device, sending without asking.
- Finding devices over Tailscale, the Windows host, folders, resuming a broken transfer, text.

## Acceptance

- Automated: wire format and limits, identity, discovery records, and a full transfer between two
  local instances covering accept, refuse, timeout, cancel, wrong size, full disk, unsafe names,
  duplicate names, rate limiting and an identity that does not match.
- The same recorded request is read identically by the Linux and Android tests.
- By hand, on the same Wi-Fi: Pixel 5 to this computer and back, with the panel and app open and
  closed; a 1 GB file; refusing; cancelling from each side; and one send to a second person's device.
