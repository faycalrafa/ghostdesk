# Specification — nearby sharing over Tailscale

Status: approved by the owner on 2026-12-25, with the file manager menu added

## Goal

Devices on one Tailscale network find each other and exchange files as they do on one Wi-Fi: with the same list,
codes and Accept or Refuse. It also works away from home, and on Wi-Fi that keeps devices apart, as happened on
2026-12-24 when two devices saw each other but could not connect.

## Requirements

1. **Computers find devices.** A Linux computer finds GhostDesk computers and phones among the online devices of its
   Tailscale network: within 15 s while someone looks at the panel or runs `ghostdesk nearby`, otherwise within 5 minutes.
2. **Phones find computers.** Android gives apps no list of Tailscale devices. The phone finds at once every
   saved computer that has a Tailscale address, and lists any other device as soon as that one contacts it.
3. **One entry per device.** A device reachable both ways is listed once. Files go over the local network when that works,
   and otherwise over Tailscale, without asking or failing first.
4. **Shown.** A device reached only over Tailscale is marked `Tailscale` in the panel, the app, the command line and the
   request. On the phone a saved computer that is also nearby is listed once, as the saved computer.
5. **Same rules.** Accept or Refuse, device codes, limits, progress, background receiving and the visibility switch
   work as on Wi-Fi. Files to a saved computer still start at once from the phone.
6. **Other people.** A Tailscale network can hold devices of several people, and yours does. They are found like any
   other, see this device's name and code, and can ask to send. Nothing is saved without Accept.

7. **File manager menu.** Right-clicking files in Dolphin, GNOME Files or Nemo offers `Send to GhostDesk` with one entry per
   device found, and the usual request on the other side. With no device found, the menu says so.

## Safety

- Device names in the menu are chosen by others: they are only labels, never part of a command, a path outside the menu's own
  folder, or a second menu entry. The command uses the device code.
- Connections from Tailscale addresses are accepted only when they arrive at this device's own Tailscale address. Other VPNs
  and carrier networks that use the same address range stay refused.
- Asking a device who it is reveals only what is announced on Wi-Fi today: id, name and type. A hidden device
  answers nobody. If it looks for others itself, it gives no name and is not listed by them.
- Being on the same Tailscale network gives no trust: every request still asks.
- These questions count toward the limit on open connections, and never open a prompt.

## Edge cases

- Tailscale off, signed out or not installed: nearby sharing works on Wi-Fi as before, without errors.
- Tailscale running without a network interface (userspace mode): not supported, and nothing breaks.
- Access rules of the Tailscale network that block port 7445: the device does not appear.
- Phone asleep or GhostDesk closed: it appears only with "Receive in the background" on. Computers contact
  a phone that does not answer at most every 5 minutes, to spare its battery, except while someone looks at the list.
- Connection only through Tailscale's relay: works, more slowly.
- Devices on version 1.7: they still work on Wi-Fi, but do not appear over Tailscale.
- The network changes during a transfer: it fails as today and can be sent again.

## Affected layers

- `linux/`, `android/`: discovery, one new message, connection rules, address choice, labels. New APK.
- Docs, `site/`, version 1.8.0. No change to `web/`, `windows/`, remote control or its access rules.

## Out of scope

- Pairing, trusted devices, and sending without asking.
- Windows, phones finding phones that never contacted them, IPv6-only Tailscale networks.
- Other VPNs, and the "Tailscale serve" web address that fails on this computer.

## Acceptance

- Automated: the new message on both sides, address rules, one entry for two addresses, falling back when the local network
  blocks the connection, hidden devices, limits, older devices, and Tailscale missing.
- By hand between the Pixel 5 and this computer: each finds the other with the phone on mobile data; one file each way;
  and one file on a Wi-Fi that keeps them apart, or with the local address blocked for the test.
- An independent security review before release, as for step 1.
