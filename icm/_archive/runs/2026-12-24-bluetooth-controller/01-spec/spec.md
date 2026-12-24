# Specification — Bluetooth controller support in the Android app

Status: approved 2026-12-24 by the owner ("Go ahead write the specs and master plan")

## Goal

Let a person pair a physical controller with their phone and play games on the computer through
GhostDesk. Today only the on-screen controller works: nothing in the viewer, the Android app or
the host reads a physical one. The computer keeps seeing the same virtual Xbox or PlayStation
controller as now; only the source of the input on the phone is new.

## Requirements

1. **Full input.** Both sticks, both triggers with their full range, the D-pad, face buttons,
   shoulders, stick presses, Select and Start reach the computer. Guide does too when Android
   passes it to the app. A button held on the controller stays held on the computer.
2. **Starts by itself.** With a session connected, the first button press on a paired controller
   turns controller mode on, using the last chosen type (Xbox if none). That press only starts it.
3. **Choice stays.** Xbox, PlayStation and Generic remain selectable in the controller menu, and
   the physical controller drives whichever is active. Generic uses the existing key mapping.
4. **Clear screen.** While a physical controller is active the on-screen controls are hidden, and
   touch works as the normal pointer. The controller menu says that a physical one is in use.
5. **Disconnect.** If it disconnects or its battery dies, everything held is released at once,
   the on-screen controls return and a short message says so. Reconnecting resumes it.
6. **Turning off.** "Turn off" in the menu stays in force until the user picks a type again or
   reconnects the controller; a button press alone does not turn it back on.
7. **No stray actions.** Controller input during a session never acts as Android Back, moves page
   focus or presses page buttons. The phone's own Back gesture and keyboards work as before.
8. **Release on interruption.** Everything held is released when the app goes to the background,
   the session ends, or a panel, menu, keyboard or connection screen opens. Input stays paused
   while one is open, and a control held throughout must be released before it counts again.
9. **Centred sticks.** A resting stick sends nothing: small drift is ignored without a jump at
   the edge of the ignored area.
10. **Words and access.** New text exists in all nine languages and is announced to screen readers.

## Edge cases

- **Already connected** before the app or session opens: works from its first button press.
- **Two controllers:** the first one used is active; others are ignored until it disconnects.
- **Different button labels** (Nintendo style): buttons map by position, not by printed letter.
- **D-pad and triggers** reported either as buttons or as axes: both work, without double presses.
- **Buttons-only controllers** and unknown extra buttons: what exists works, the rest is ignored.
- **Session reconnect:** the controller is set up again without another menu visit.
- **No access to `/dev/uinput`, or a Windows host:** nothing starts by itself and no keys are
  typed unexpectedly. A short message points to the menu, where Generic can be chosen.
- **Layout editor open:** the physical controller is ignored until it closes.
- **Old app with new host, or new app with old host:** the on-screen controller works as before.

## Affected layers

- `android/`: read the controller and pass its state to the page; a new APK is required.
- `web/`: use that state in place of the touch state, with the menu, messages and translations.
- `linux/`, `windows/`: no input or protocol change expected; existing messages `0x20`–`0x22`.
- Docs and release: feature catalog, `site/`, and the version increment.

The app reads the controller natively rather than through the browser's Gamepad API, because
that API is limited to secure pages and saved computers may use a plain `http://` address.

## Out of scope

- Rumble, gyro, touchpad, controller battery level and lights.
- Several players, and remapping of Xbox or PlayStation buttons.
- Controllers in a normal phone or desktop browser, and virtual controllers on Windows hosts.
- Reducing stream delay. The controller's own Bluetooth link adds some delay.

## Acceptance

- Unit tests (Android and JS) cover: every button and axis, D-pad and triggers in both forms,
  drift, two controllers, disconnect, turning off, pausing under a menu, and old/new pairings.
- All checks in `icm/_rules/11-stack-adapters.md` pass, and the APK has the permanent signature.
- **By hand, on the Pixel 5 with a real Bluetooth controller:** on a gamepad test page opened on
  the computer, every control responds and returns to rest; B never leaves the viewer; switching
  the controller off mid-press leaves nothing stuck. The user must do or assist with this step.
