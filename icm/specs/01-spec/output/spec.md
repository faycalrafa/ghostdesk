# Specification — Find everyone, call anyone

Status: approved 2026-12-27 by faycal (auto-proceed)

Input: `icm/specs/01-spec/input/request.md` (request and answers), `icm/specs/01-spec/input/findings.md` (F1 to F12).

## Goal

Lightsout finds every device that can be reached, shows people instead of devices, and lets two people call each other, with camera or screen added when they want. A computer can be switched on as a node that keeps messages for people who are away and passes connections on. People who share no network find each other by username and device code, without a server of ours. One release: 3.1.0.

## Requirements

### Finding devices

1. A device is found on **every** network the computer or phone is on, own hotspots included, within 5 s of both being on. It is found also when the router drops multicast.
2. A device on the network of the router **above** ours (192.168.1.x seen from 192.168.0.x) is found from the inner side, and both sides then list each other and can chat, call and send files in both directions, although only the inner one can connect.
3. `Scan nearby` runs every way of finding at once. `ghostdesk nearby scan` prints each way, the networks tried and how many answered.

### People and friends

4. The friends list shows **one entry for each person**, with the username. Their devices are on the person's page only.
5. A friend request accepted on any device makes both people friends on **all** devices of both.
6. A person who is on the same network, or on the network of a friend's node, and is no friend yet, has an `Add friend` icon on the card. When they asked first, the card shows an `Accept` icon instead; the request also comes as a notification and **stays** until answered.
7. Devices of friends and of others carry the username of their owner.

### QR

8. Settings and the add menu show an own QR code. Scanning a friend's code sends a friend request that is accepted without a further question, as the code was shown on purpose. Scanning the code `Add my own device` on a signed-in device puts the phone into the same account without typing the passkey. Codes work once and for 5 minutes. The phone scans; the computer only shows.

### Calls

9. In a chat a `Call` button replaces `Talk live`. It rings on every device of the other person in reach for 45 s; the first that answers takes it.
10. During a call each side can mute, add or stop its camera, and add or stop its screen.
11. During a call each side can ask to **see** or to **control** the other's screen; the other one decides each time. A computer and a phone can be controlled. On a phone, control needs the accessibility service, and Android itself asks each time before the screen is shared.
12. For own devices the same view and control starts from the device page, without a ringing call. An own phone still shows Android's question.

### Channels

13. A channel that somebody opens is seen by every device nearby, and anybody nearby can join. The owner may lock it: then joining asks the owner, who accepts or refuses. Open is the default.
14. Seeing channels needs no switch. The microphone still opens only while the button is held.

### Node

15. `Settings → Node` on the computer switches it to a node (off by default), with a storage limit and its own log. It works with the window closed.
16. A node keeps messages for anyone nearby whose receiver is away, sealed for the receiver, and delivers them when the receiver appears.
17. Nodes that reach each other share the devices they know, the **waiting** messages and the list of **done** jobs, never a chat history. A message is shown once, and a node that hears a job is done deletes it.
18. A node passes connections on between devices that cannot reach each other directly.

### Over the internet

19. `Reach me over the internet` (off by default, on phone and computer) makes a device findable for people who know the **username and device code**. Nobody else sees it, and it never appears in a list by itself.
20. `Add by username` finds such a device and sends a friend request. Friends found once are reached again without typing.
21. The order is: direct → through a node → Nostr relays, the last for messages and call setup only. No server of ours, no account.

## Edge cases

- **Older versions (3.0.x, 2.x):** still found, friends stay friends, chat and files work. They get no call, no lasting request and no node mail; the app says "Update the app on <name>'s device."
- **Two entries of one friend today:** joined into one when the person's card is known; nothing is lost, `remote` stays on when it was on for any of them.
- **Two people with the same username:** the username proves nothing; two entries, told apart by the device code.
- **Same private range on both routers** (both 192.168.0.x): the outer network cannot be told apart; no outer search, the devices need a node, Tailscale or the internet switch.
- **Same message delivered by two nodes, its writer and a relay at once:** shown once.
- **A node lies:** it cannot read a message, cannot mark it done (that needs the receiver's signature), and can only withhold it; the writer keeps its own copy until done.
- **A node is full:** it says so; the message stays with the writer and other nodes.
- **Receiver away for longer than 7 days:** nodes delete; the writer's own devices still deliver.
- **Two networks that allow no direct connection and no node:** messages and the ring arrive through Nostr; a call says "No direct way to <name>. A computer in node mode would help."
- **Phone locks while it shares its screen:** Android ends the sharing; the call goes on and says so.
- **Call while another call runs:** the caller hears `busy`. A normal phone call ends nothing by itself; the microphone is muted.
- **Lost QR code:** worthless after 5 minutes or one use.
- **Metered mobile data:** no DHT on mobile data in the background; Nostr stays connected only while the internet switch is on.

## Affected layers

Protocol (`icm/docs/nearby-services.md`, new `icm/docs/reach.md`), `shared/`, `linux/`, `android/`, `desktop/`, `site/`, docs, CI (NDK). Not `windows/`, not `web/` but for strings.

## Out of scope

- Unlocking or starting to watch a phone that nobody holds: Android does not allow it without its owner.
- Group calls; video in channels; recording calls.
- Hiding who talks to whom: neither the DHT nor Nostr does that.
- Windows; a QR scanner on the computer; Tor and Yggdrasil.
- Changes to unlock (`POST /api/session/unlock`) and to the account.

## Privacy, said plainly in the app

- With the internet switch on, whoever knows the username and device code can learn the device's internet address.
- Nostr relays see addresses and times, not contents. DHT nodes see an address and a random-looking number.
- A node sees which devices a waiting message is for and how large it is, not who wrote it or what it says.

## Acceptance

- Every command of `04-verify` passes; the new blocks `reach-e2e` (two routers, hotspot, node, duplicate delivery) and `net-e2e` (DHT and relay fakes) pass.
- By hand, with this computer, the Pixel 5 and the OnePlus 8T: OnePlus on 192.168.1.x and the computer on 192.168.0.x list each other within 15 s and chat both ways; the computer shares a hotspot and finds a phone on it; nouh appears once; a call with camera, then phone screen, then control from the computer; a message to a phone that is off arrives through the node after its writer went off, once; a call and a message with one phone on mobile data and the internet switch on.
