# android — context

One job: native Kotlin/Compose Android companion app (`com.ghostdesk.android`) for pairing,
saving multiple hosts, sharing files/text, exchanging files with nearby devices, and launching the GhostDesk WebView viewer with
native clipboard bridging.

## Public interfaces

- `MainActivity` — host Hub, settings sheet, and `ACTION_SEND`/`ACTION_SEND_MULTIPLE` share receiver.
- `ViewerActivity` + `ViewerClipboardBridge` — fullscreen WebView with `tr_auth` cookie pre-seeding, `onShowFileChooser`, `DownloadManager`, and `window.GhostDeskAndroid` (`readClipboard`, `writeClipboardText`, `openHosts`, `gamepadSupported`, `vibrate`).
- `ViewerController` + `ControllerState` — read one physical controller and pass its state to `window.__ghostdeskController`; its keys never act as Back.
- `ViewerHaptics` — one-shot vibration clamped to 1-50 ms; needs the `VIBRATE` permission.
- `data/` — `MachineRepository` (`machines.json`); `mergeMachines` makes the entries of one computer (same nearby id) one card that keeps each other address with its token in `SavedMachine.addresses`. An address that answers with another id is shown offline. Opening a saved computer asks all its addresses at once (`MachineRoute.pickAddress`, a LAN answer first); a request to control that did not reach it falls back to this.
- `HostApiClient` — `POST /api/auth`, `GET /api/status`, `POST /api/files/upload`, `POST /api/clipboard` (sends matching `Origin` header).
- `nearby/` — nearby sharing with the same protocol as `linux/src/nearby/`: `NearbyHub` (the one entry point: state, settings, `setAccount`, `send`, `answer`, `connect`, `pairAgain`, `unpair`, `addFriend`, `endFriend`), `NearbyDiscovery`, `NearbyTailnet` (asks saved computers on Tailscale, keeps devices that call), `NearbyIdentity`, `NearbyTransfer`, `NearbyReceive`, `NearbyTracker`, `NearbyGuard`, `NearbyWatchdog`, `NearbyNames`, `NearbyStorage`, `NearbyService`, `NearbyNotifications`. Account and pairing: `NearbyAccount`, `NearbyAuto` (pairs by itself), `NearbyPairer`, `NearbyPairing`, `NearbySrp`, `NearbyTrust`; asking to control: `NearbyAccess`; service channels (`icm/docs/nearby-services.md`): `NearbyServices` (registry, prompts), `NearbyChannel`; `NearbyFriends` (`friends.json` and the service `friend`); messages `NearbyWire*`.
- `chat/` — the service `chat` (C4), as `linux/src/services/gd_chat.c`: `ChatService` (accept, block, retry; reached as `NearbyHub.chat` and `inChat`), `ChatStore` (history and `chat.json` in `noBackupFilesDir/chat`). Screens in `ui/chat/`; screens and their back stack in `AppRoutes`.
- `remote/` — the service `remote` (C5), both sides: `RemoteWire` (packets), `RemoteSender` (`RemoteOutput`, the network output, `RemoteLinks`, `RemoteKeys` for the phone's volume keys), `ControllerSnapshot`; as the target `RemoteTarget` (who may, packets, notification with Stop), `RemoteAccessibilityService`, `RemoteCursor`. It imports nothing from `ui/`. `FriendGuard` keeps a friend out of GhostDesk itself; `BluetoothRemote` (`RemoteOutput` over `BluetoothHidDevice`), `HidReports`, `HidKeymap` for this phone as a Bluetooth controller. Screens in `ui/remote/` (remote, trackpad, keyboard, gamepad, `BluetoothPane`); the switch is explained in `ui/settings/RemoteSettings`.
- `walkie/` — the service `walkie` (C6), as `linux/src/services/gd_walkie*.c`: `WalkieService` (protocol, clock and actions; `state`, reached as `NearbyHub.walkie`) on `WalkieLine` (members, floor, button), `WalkieRoom` (rules), `JitterBuffer`, `WalkieSound` (`WalkieAudio`: microphone, speaker, tones), `WalkieWords`. The microphone is open only while the key is held and the app is on screen. Not run on a device.
- `folders/` — the service `folder` (C7), as `linux/src/services/gd_share*.c`: `FolderHost` (the sharing side and the owner's actions, reached as `NearbyHub.folders`), `FolderVisit` (`folders.visit`: another device's folders), `ShareStore` (`shares.json` in `noBackupFilesDir/folders`), `ShareTree` (`ShareFiles` rules; `DocumentsTree` over `DocumentsContract`, a folder kept with `DocumentsTree.keep`). Levels and ticked devices are checked at every request; provider ids are never sent. No screen yet; not run on a device.
- `av/` — the service `av` (C8), as `linux/src/services/gd_av.c`: `AvService` (rules, sessions, `shown`; reached as `NearbyHub.av`), `AvAudio` (play, microphone, sound of this phone from Android 10), `AvCamera` (CameraX to JPEG), `AvPicture` (NV21, turned upright inside the same size), `AvForegroundService` (notice with Stop, request notifications; only the service types in use), `ConsentActivity`. Microphone and camera are granted only by `ConsentActivity`, each time, also for own devices; any other answer gets `permission`. No screen yet offers "play this phone's sound there" (`ConsentActivity.share`); not run on a device.
- `ui/hub/HubDevices` (`hubGroups`, the only place that says what is one device), `DeviceCard`, `StrangerSheet`, `HubConnect`; `ui/account/AccountScreen` (first start and settings); `ui/share/ShareTargetDialog`; `ui/ghost/` (`GhostCanvas`, `GhostState`: the mascot, still when system animations are off; `ui/viewer/ViewerCover` uses it while loading or unreachable); `ui/nearby/` (transfers, `PairedDevices` as `My devices`, `SafeDialog` against early and covered taps, `PromptDialog` for service requests).

## Invariants and gotchas

- Signing: one permanent key; `verifySigningKey` in `app/build.gradle.kts` checks it against `signing-cert.sha256` (`icm/_rules/05-security-and-secrets.md` §6).
- Unit tests: `ApkUpdaterTest`, `ControllerStateTest`, `UrlParserTest`, `ViewerHapticsTest`, `NearbyHubTest`, `NearbyTailnetTest`, `NearbyScreensTest`, `HubDevicesTest`, `HubConnectTest`, `MachineMergeTest`, `MachineRouteTest`, `NearbyAutoTest`, `NearbyAccessTest`; `NearbyPromptTest`; `NearbyFriendsTest`; `ChatTest`; `RemoteWireTest`; `RemoteTargetTest`; `HidReportsTest`; `WalkieTest`; `FolderTest`; `AvTest`; `NearbyPairingRulesTest`, `NearbyPairingTest`, `NearbyPairedTest`; `NearbyInteropTest` runs through `.blocks/nearby-e2e.py --android`. `src/sharedTest` runs on the computer and on a device, `src/androidTest` on a device or emulator only (`.blocks/android-shots.py`).
- The debug build is a separate app, `com.ghostdesk.android.debug`, so device tests never touch the real one.
- Any app can start `MainActivity` with a share: `isOthersContent` checks every link first, and nothing is sent without a tap.
- The nearby key lives in the Android Keystore and cannot be read out. Get settings from `NearbyHub.settings(context)`; a second `SettingsRepository` would overwrite changes. For the same reason `MachineRepository.shared(context)` gives out the only list of saved computers.
- A paired device (same username and passkey) sends files without asking and lets this phone control its computer. A username alone proves nothing. A viewer of another person's computer is untrusted: no clipboard, and its address is never saved. Account and devices are in `noBackupFilesDir/nearby`; the passkey is never stored. Nothing of the app is backed up or moved to a new phone (`data_extraction_rules.xml`). Java strings and numbers cannot be wiped.
- The phone looks for devices only while the app is open; `Receive in the background` keeps it announced and listening. The viewer does not count as open.
- The accessibility service acts only when a `RemoteSession` of an open channel calls it: no events, nothing kept or logged. Text goes into a password field only from an own device and only while it is empty; a locked phone obeys only own devices. While a GhostDesk window, or a system window naming it (its settings, its notifications), is on screen, a friend only moves the pointer, goes Back or Home and uses the sound and media keys.
- The Bluetooth controller is registered only while its screen is on view; every report is sent empty before it leaves. It has not been run on a real device.
- `Context.VIBRATOR_SERVICE` is deprecated but kept because minSdk is 26.
- The gamepad bridge has not been run on a real device.
- Matte monochrome Material 3 theme (`#111113`/`#171719`/`#1B1B1E`/`#F4F4F5` dark default + light mode) matching the desktop UI.
- Saved machines and settings persist via `AtomicFile` JSON (`machines.json`, `settings.json`, with `receiveInBackground` and `who`, which replaced `nearbyVisible`; a damaged file means `nobody`).
- Keep `android/app/build/`, `android/.gradle/`, `android/.kotlin/`, and `android/local.properties` untracked.

## Applies

- `icm/_rules/05-security-and-secrets.md` — cookie & token handling, `Origin` header on POSTs
- `icm/_rules/07-file-size-and-boundaries.md` — file caps & boundaries
- `icm/_rules/11-stack-adapters.md` — exact Android SDK/JDK/Gradle versions and build commands
- `icm/_rules/12-feature-catalog.md` — document companion app features in `icm/docs/features.md`
