# android — context

One job: native Kotlin/Compose Android companion app (`com.ghostdesk.android`) for pairing,
saving multiple hosts, sharing files/text, and launching the GhostDesk WebView viewer with
native clipboard bridging.

## Public interfaces

- `MainActivity` — host Hub, settings sheet, QR navigation, and `ACTION_SEND`/`ACTION_SEND_MULTIPLE` share receiver.
- `QrScannerScreen` — CameraX + offline ZXing QR scanner parsing `/T/<code>`, `/t/<code>`, `?token=`, and bare host URLs.
- `ViewerActivity` + `ViewerClipboardBridge` — fullscreen WebView with `tr_auth` cookie pre-seeding, `onShowFileChooser`, `DownloadManager`, and `window.GhostDeskAndroid` (`readClipboard`, `writeClipboardText`, `openHosts`, `gamepadSupported`, `vibrate`).
- `ViewerController` + `ControllerState` — read one physical controller and pass its state to `window.__ghostdeskController`; its keys never act as Back.
- `ViewerHaptics` — one-shot vibration clamped to 1-50 ms; needs the `VIBRATE` permission.
- `HostApiClient` — `POST /api/auth`, `GET /api/status`, `POST /api/files/upload`, `POST /api/clipboard` (sends matching `Origin` header).

## Invariants and gotchas

- Signing: one permanent key; `verifySigningKey` in `app/build.gradle.kts` checks it against `signing-cert.sha256` (`icm/_rules/05-security-and-secrets.md` §6).
- Unit tests: `ApkUpdaterTest`, `ControllerStateTest`, `UrlParserTest`, `ViewerHapticsTest`.
- `Context.VIBRATOR_SERVICE` is deprecated but kept because minSdk is 26.
- The gamepad bridge has not been run on a real device.
- Matte monochrome Material 3 theme (`#111113`/`#171719`/`#1B1B1E`/`#F4F4F5` dark default + light mode) matching the desktop UI.
- Saved machines and settings persist via `AtomicFile` JSON (`machines.json`, `settings.json`).
- Keep `android/app/build/`, `android/.gradle/`, `android/.kotlin/`, and `android/local.properties` untracked.

## Applies

- `icm/_rules/05-security-and-secrets.md` — cookie & token handling, `Origin` header on POSTs
- `icm/_rules/07-file-size-and-boundaries.md` — file caps & boundaries
- `icm/_rules/11-stack-adapters.md` — exact Android SDK/JDK/Gradle versions and build commands
- `icm/_rules/12-feature-catalog.md` — document companion app features in `icm/docs/features.md`
