# Specification — Lightsout 3.0.0: people, chats that travel, and a new name

Status: approved 2026-12-26 by Faycal Rafa (`continue`); requirement 19 confirmed by the owner 2026-12-26

## Goal

GhostDesk becomes **Lightsout**. Chat is between people, not devices, and is the first thing one sees. It
carries text, emoji, photos, files and voice messages. The devices of one person share one history, and the
person's computers deliver what a phone left behind. The walkie-talkie becomes "Talk live", an option inside
a chat.

## Requirements

### People

1. Every person has one identity on all their own devices. Others see one contact with one conversation, whichever
   device wrote. A device without an account is a person of its own.
2. Own devices never appear in the chat list, in "New chat", or as a contact. They stay in Devices.
3. Whoever wrote with an older version stays a contact by device, and joins the person's conversation, with its
   history, once that device is updated.
4. Blocking, accepting, clearing and the "Talk live" choice hold for the person and on all own devices.

### Chats that travel

5. Messages, their states, contacts and media up to 1 MB (1 048 576 bytes) are the same on all own devices, a
   few seconds after two of them reach each other.
6. A message goes to every own device in reach at once. Any own device that has it and reaches the other person
   delivers it. A phone that wrote and went offline needs nothing more.
7. The writer sees: a clock (only here), one tick (one of my computers has it), two dim ticks (delivered), two
   bright ticks (read). When the phone comes back it shows the new states and new messages without a tap.
8. A message arrives once, whoever and however many deliver it.
9. A message counts as delivered once any device of the other person has stored it, with its media.

### Media

10. Photos, files and voice messages can be sent by the attach button; on the desktop also by dropping and pasting,
    on Android also from another app's Share.
11. A photo is sent as a JPEG of at most 1600 px and 1 MB without location data. "Send as file" sends the original.
12. A file above 1 MB is an offer: name, size and a small picture travel like any message; the content is fetched on
    tap, directly from the device that has it, while both are on. Otherwise the row says "Waiting for <name>'s device".
13. Received media up to 1 MB show at once in the conversation. Photos open large and can be saved. Files are saved
    to Downloads on tap.
14. Holding the microphone records a voice message, at most 5 minutes; sliding away throws it away.
15. A message can be answered with a quote, gets one reaction from each side, and can be deleted here (on all own devices).
    A message of 1 to 3 emoji alone is shown large. The desktop has an emoji picker; Android uses its keyboard.

### Talk live

16. A chat's bar has "Talk live". It opens a talk strip above the composer: hold to talk, live, no ringing screen. The
    conversation stays usable.
17. The other person chooses for each contact: ask (default), let in, off.
18. The separate Radio tab (desktop) and the swipe page (Android) are gone. Channels with several people are reached
    from the Chats page and use the normal colours of the app.

### Asking from a chat (assumed, see Open question)

19. The attach menu has "Ask for…": control their computer, see their screen, open their shared folders. It starts the
    present request, which the other person answers as today; the chat keeps a line about it.

### Name

20. The visible name is Lightsout everywhere: app, windows, tray, notifications, viewer, command output, site,
    README. The new logo and icon replace the old ones. An installed GhostDesk updates to Lightsout and keeps its data.

## Decisions (change them here before approval)

| # | Decision | Why |
|---|---|---|
| D1 | Technical names stay: `com.ghostdesk.android`, package, binary, service and file names, `~/.config/ghostdesk`, protocol words, release file names, repository URL | A new Android id is a new app: no update, data lost. Installed versions look for the old file names. A command `lightsout` is added beside `ghostdesk` |
| D2 | Only a person's **own** computers hold and deliver their messages, not computers of others | Needs no trust in a third party. It is the case described |
| D3 | "In reach" means what it means today: same network, Tailscale, Bluetooth, direct Wi-Fi | There is no server on the Internet. Two people on different networks without Tailscale do not meet; that is roadmap TODO 1 |
| D4 | The person key is random and shared between own devices, never made from the passkey | A public key made from the passkey would let anybody test passkeys offline |
| D5 | Chats is the first tab and the start page on phone and desktop; a TV keeps its start screen | "chat being the dominant ui" |
| D6 | Old conversations between own devices are kept on disk in `chat/own/` and no longer shown | Nothing is deleted silently |
| D7 | Friendship, control, screen and folder rights stay per device | A right to control a computer must not spread by itself |

## Edge cases

- Two own devices wrote before they first met: both histories are merged, order by time first seen.
- Two own devices that made different person keys: the older one wins; contacts accept the change by the old key's signature.
- An own device is removed: the others get a new person key and tell contacts. The removed device keeps what it had
  and becomes another person to everybody.
- The account is removed or changed on a device: its chats stay there, and it becomes a new person.
- The same message from two devices at once, or again after an ack was lost: one message, acknowledged each time.
- A media file is damaged or missing: asked for once more, then shown as "No longer available"; the text is kept.
- Storage full: "This message could not be saved." and what was typed stays.
- A blocked person's other devices are blocked too. A stranger is asked about once for the person.
- `who` = paired: a friend's other devices named by the friend's signed card may chat, and nothing else.
- Clock wrong on one side: order uses the time of first arrival, never later than now.
- History above 1000 messages in one chat: the oldest go, on every device alike, and do not come back.
- Old version on the other side: text works as today; media is not offered ("Update the app on <name>'s device").
- No `libopus` or Android 9: no voice messages can be recorded; received ones say why they cannot be played.

## Out of scope

- Group chats, calls with ringing, video calls, an Internet relay, other people's computers as relays.
- Encryption of the history on disk, search in messages, editing, "delete for everyone", stickers, GIF search,
  a switch for read marks, typing marks, translating the Android app.
- Renaming the GitHub repository (the owner's step; GitHub forwards the old address).
- `windows/`: paused; it only keeps building with its present name.

## Affected layers

Linux host (person, chat store, wire, media, sync, walkie), Android (the same and its screens), desktop app (bridge and
chat pages), viewer (name and icon), packaging, site, docs. The local hub API changes; the only caller is the desktop app.

## Acceptance

1. Automated: `test_person`, `test_chat`, `test_chat_media`, `test_sync`, `test_walkie`, `PersonTest`, `ChatTest`, `SyncTest`,
   desktop tests, and `.blocks/nearby-e2e.py --android` with a phone that writes, leaves, and learns of delivery later.
2. By hand, on the Pixel 5 and this computer, with a second person's device: the script in the plan's Slice 20.
3. `check_ui.py` prints `"ok": true`, and pictures of each new screen lie beside its sibling's.

## Open question

The request says "from chat a user can request" and stops there. Requirement 19 is what the plan assumes. It is one slice
(18) that nothing else needs.
