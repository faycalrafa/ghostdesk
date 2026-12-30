# UI kit

What the screens are made of. How to use it: `icm/_rules/15-ui-consistency.md`. Colours, type and spacing:
`icm/_rules/13-design-language.md`. A component that is not listed here does not exist: add its row in the
change that adds it. Paths are relative to `desktop/src/ui/` and to
`android/app/src/main/java/com/ghostdesk/android/`.

## Desktop components

| Need | Component | File | Variants, limits, when not |
|---|---|---|---|
| Button | `Button` | `parts/Button.tsx` | `kind`: `primary` once per view, `plain` (default), `quiet`, `danger`; `size="large"` only for the one action of an empty page |
| Icon-only button | `IconButton` | `parts/Button.tsx` | `label` is its name and its tip; bars and rows |
| Icon | `Icon` | `parts/Icon.tsx` | 24-unit line drawings of 1.75; 18 in buttons and menus, 20 in rows and bars, 22 in the rail. A new one is a path added to `PATHS`; `lock` marks what must be asked for |
| Row | `Row` | `parts/Row.tsx` | `icon` or `lead`, `presence`, `title`, `text`, `end`, `current`, `dim`; without `onClick` it is not a button |
| Row with quick actions | `.personLine`: `Row`, then `IconButton`; `QuickControl`, `QuickCall` | `devices/quick.tsx`, `devices/devices.css` | two icons at most; a button never stands inside a `Row` that has `onClick`; long names are cut, the buttons stay |
| Picture of a person | `Avatar` | `parts/Avatar.tsx` | circle with the picture (`person`, `face`), else the first letter, and `presence`; a person (chats, and the people in the device list); a device is a `Tile` |
| Choices that are not a menu of actions | `Popover` | `parts/Popover.tsx` | the `.menu` box in a `.menuPlace`; `columns` for the arrow keys; reactions, attach, emoji |
| The other screen of a call or live session | `SharedScreen` | `live/SharedScreen.tsx` | frame of 2 px in the accent while controlled |
| Two versions differ | `VersionBar` | `shell/VersionBar.tsx` | a `.linkBar` on every page with the one action that ends it |
| A call that goes on | `CallBar` | `call/CallBar.tsx` | a `.linkBar` on every page but the call's own, leads back; a ringing call uses the `.request` frame (`call/Ringing.tsx`); a channel is not this |
| A live screen that goes on | `LiveBar` | `live/LiveBar.tsx` | a `.linkBar` on every page but the live page, leads back or stops; on the shown side shows only `Stop` |
| Emoji | `EmojiPicker` | `chat/EmojiPicker.tsx` | the groups of `web/emoji.json`; only in the composer |
| Picture of a device | `Tile` | `parts/Row.tsx` | inside `Row` or a page head; `large` on a detail page |
| Unread count | `Badge` | `parts/Row.tsx` | shows nothing at 0, `99+` above 99 |
| Group of rows | `Card` | `parts/Row.tsx` | `title` above, `note` below; never inside another card |
| Switch | `SwitchRow` | `parts/Switch.tsx` | the whole line is the target |
| Choice of one, each explained | `Choice` | `parts/Switch.tsx` | two to five options |
| Views of one thing | `Tabs` | `parts/Tabs.tsx` | two to four |
| Rare actions | `Menu` | `parts/Menu.tsx` | three dots at the end of a page head; what destroys comes last with `danger` |
| Question | `Dialog` | `parts/Dialog.tsx` | `confirm` is a verb; `danger` for loss |
| More about one thing | `Sheet` | `parts/Dialog.tsx` | from the right, one action in `foot` |
| The own picture | `FaceDialog` | `settings/FaceDialog.tsx` | a `Dialog` with a 256 px square: drag or arrow keys move, slider and +/− zoom |
| Text field | `.field`, `.fieldLabel`, `.input`, `.fieldError` | `theme/parts.css` | see `settings/AccountDialog.tsx` |
| Result of an action | `say()`, `act()` | `act.ts` | drawn by `parts/Toast.tsx`; `act` reports failures itself |
| Nothing here | `Empty` | `parts/Empty.tsx` | `mood` from `icm/_rules/14-mascot.md`; `small` in a list pane |
| Request of another device | `Requests` | `requests/Requests.tsx` | the only thing that may appear over a page by itself |
| QR code | `QrCode` | `parts/QrCode.tsx` | rows of 0 and 1; black on white in both themes, 220 px; only for what a camera scans |
| Reading a QR picture | `readQr` | `ui/qr.ts` | a chosen, dropped or pasted picture; no camera |
| Progress | `.progress` on `<progress>` | `theme/parts.css` | |

## Desktop page frames

| Recipe | Frame and slots | Best example to open |
|---|---|---|
| List | `ListPane` (`title`, `onBack` for a page of a part, `actions`, `foot`) → `Row` in `<section>` with `.listTitle` | `chat/ChatList.tsx` |
| Detail | `.page` → `PageHead` (`Tile`, `.headWords`, `.headEnd` with `Menu`) → `.pageBody` → `Card` | `devices/DevicePage.tsx` |
| Conversation | `.page` → `PageHead` → `.messages` → `.composerPlace` with `.composer` | `chat/Thread.tsx` |
| Settings | `.page` → `PageTitle` → `.pageBody` → `Card` → `SwitchRow`, `Choice`, `Row` | `settings/Privacy.tsx` |

A place in the window is a field of `Place` in `nav.ts`; `shell/Shell.tsx` pairs each list with its page.

## Android components

| Need | Component | File | Variants, limits, when not |
|---|---|---|---|
| Bar of a page | `PageBar` | `ui/shell/PageParts.kt` | `onBack` only above another page; at most two icon actions; `lead` and `state` for a conversation |
| Picture of a person | `Avatar` | `ui/shell/Avatar.kt` | circle with the picture (`person`), else the first letter, and a presence dot; 44 in the list, 36 in the bar; a person (chats, friends, calls, the own account) |
| The own picture | `FaceSetting`, `FaceCrop` | `ui/account/FaceCrop.kt` | first card of the account page; the crop is a full page: drag and pinch in a square, then `Save` |
| Button | Material `Button`, `TextButton` with `shape = MaterialTheme.shapes.small` | — | one filled `Button` per screen; dialogs use `TextButton` |
| Icon-only button | Material `IconButton` | — | `contentDescription` always; icons from `Icons.Outlined`, `Icons.Filled` only for the chosen tab |
| Row that opens something | `PageRow` with `RowLine` | `ui/shell/PageParts.kt` | a card of its own; not for long lists |
| Picture in a card or row | `IconTile` | `ui/shell/PageParts.kt` | 40dp; 48dp at the top of a sheet |
| Row of a long list | `ChatRow` | `ui/chat/ChatListScreen.kt` | `Avatar`, 72dp high, no card |
| Views of one thing | `Segments` | `ui/shell/PageParts.kt` | two to four |
| Sheet | `AppSheet` | `ui/shell/AppSheet.kt` | never `ModalBottomSheet` directly |
| Tiles and rows of actions in a sheet | `ActionTile`, `ActionRow` | `ui/hub/DeviceSheet.kt` | `internal`, one `SheetAction` each; `blocked`: dimmed, stays focusable, a tap says why in a toast (`blockedWhy`). A long press on a device or friend opens `Connection` |
| Question | `AlertDialog` with `dialogHairline()`, `containerColor = surfaceContainer`, `tonalElevation = 0.dp` | `ui/hub/DeviceSheet.kt` | cancel first; loss in `LocalAppTokens.current.danger` |
| Request of another device | `PromptDialog`, `SafeDialog` | `ui/nearby/` | guards against early and covered taps |
| Switch with explanation | `SettingSwitchRow` in `SettingsCard`, `CardLine` between | `ui/settings/SettingRow.kt` | |
| Nothing here | `GhostState` | `ui/ghost/GhostState.kt` | one per screen |
| QR code | `QrPicture` | `ui/qr/QrShowScreen.kt` | black on white in both themes, 220dp; `internal`, reused by `ServerSheet`; only for what a camera scans |
| Unread count | Material `Badge` in `primary` | `ui/chat/ChatListScreen.kt` | |
| Message field | `ChatComposer` | `ui/chat/ChatComposer.kt` | attach, field, microphone or send; recording takes its place |
| Message | `Bubble`, `Quote` | `ui/chat/ChatBubble.kt` | a conversation only |
| A call that goes on | `CallBar` | `ui/call/CallParts.kt` | on top of every page but the call's own, leads back; above `LiveBar` when both run |
| A live screen that goes on | `LiveBar` | `ui/live/LiveBar.kt` | on top of every page but the live screen's own, leads back or stops; on the shown side shows only `Stop` |
| A ringing call | `RingScreen`, `RingDialog` | `ui/call/RingScreen.kt` | the whole screen; on a TV the dialog |
| Picture of a call | `VideoView` | `ui/call/CallParts.kt` | a call only |
| The other screen of a call or live session | `SharedScreen` | `ui/live/SharedScreen.kt` | a border in `primary` while controlled |
| Live screen request | `LiveAsk`, `LiveAskDialog` | `ui/live/LiveAsk.kt` | friend's view/control request (R21) using `Question` |
| Transfer in progress | `TransferProgressCard` | `ui/hub/HubParts.kt` | |
| A transfer in the list | `TransferRow` | `ui/transfers/TransferRow.kt` | one button for what is next, the rest in its menu |
| A file or folder in a list | `EntryRow` | `ui/folders/FolderParts.kt` | `note` beside size and date |
| TV focus | `tvFocus()`, `tvPadding()`, `tvFieldExit()` | `theme/Focus.kt` | on every new control and page |

## Android page frames

| Recipe | Frame and slots | Best example to open |
|---|---|---|
| List | `Scaffold(containerColor = background)` → `PageBar` → `LazyColumn` or `GhostState` | `ui/chat/ChatListScreen.kt` |
| Conversation | `Scaffold` → `PageBar` with `Avatar` → `LazyColumn(reverseLayout = true)` → composer with `imePadding()` | `ui/chat/ConversationView.kt` |
| Settings | `Scaffold` → `PageBar` → scrolling column of `SettingsCard` | `ui/settings/SettingsPages.kt` |
| Sheet about one thing | `AppSheet` → head with `IconTile` → tiles → rows | `ui/hub/DeviceSheet.kt` |

Tabs are `MainTab` and pages are `FeatureRoutes`, both in `AppRoutes.kt`.

## Measures

| Thing | Desktop | Android |
|---|---|---|
| Bar | 72, narrow 64 | Material bar, 64 |
| Row | 56 at least | 72 at least |
| List pane | 288 wide | 320 wide from 840dp |
| Bubble | at most 560 or 82 % | at most 300dp |
| Two halves side by side from | 720px | 840dp in chats; rail instead of bar from 600dp |

## Words

Desktop and viewer strings go through `t()` and exist in all nine languages; add them with
`.blocks/i18n-add.py`. Android has no translations: its strings are English in the Kotlin files, in the
same words as `desktop/src/ui/words/en.json`.

## Known exceptions — do not copy

- `.menu` and `.request` in `desktop/src/ui/theme/dialogs.css` have a shadow in the canvas colour.

## Pictures

- Desktop: `python3 .blocks/desktop-shots.py --out <dir> --steps steps.json` after `bun run build`.
- Android: `python3 .blocks/phone-shots.py --serial <id> --steps steps.json --out <dir>` on a phone.
- Viewer: `python3 .blocks/web-shots.py --out <dir> --sizes 412x915 --states menu,control`.
