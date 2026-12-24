# Specification — Viewer control redesign and mobile virtual gamepad

Status: approved 2026-12-24 by owner, with added requirement E (neat, consistent spacing everywhere)

## Goal

Make the viewer's top dock coherent on a phone: one Control Center page instead of three
overlapping settings surfaces, and one place for connection stats. Add a virtual gamepad to the
Android app that the Linux host exposes as a real Xbox or PlayStation controller, plus a generic
layout that sends keyboard and mouse input.

The Linux portability request is a study, not a change in this run. Its result is in
`icm/docs/linux-portability-feasibility.md`.

## Requirements

### A. Dock and Control Center

1. The compact dock holds, in order: Pin, fps/ms pill, Mouse, Controller (Android app only), `⋯`.
   Every control has the same height, radius, and resting background. Pressed state uses the
   neutral active token, not blue, and status dots have no glow (`icm/_rules/11-stack-adapters.md`).
2. The `⋯` menu holds quick actions only: Display, Sound, Clipboard, Send file, and one
   **Control Center** entry. Full screen and Update host appear only when they apply.
3. Control Center is one scrolling page that replaces the Stream panel, the settings dialog and its
   tabs, and the separate Physical screen entry. Sections, in order:
   - **Session:** session mode, one Physical screen on/off switch, unlock box when locked.
   - **Stream:** one quality choice, Stats HUD switch, and a collapsed Advanced group (codec, HDR,
     encoder, decoder, connection path).
   - **Input:** pointer mode, Ctrl/Cmd swap, Ctrl+Alt+Del where supported, controller settings.
   - **Host:** session code, updates, wakeable peers, version, licence.
4. On desktop widths, the Stream, Screen Off, and Settings buttons become one Control Center button.
5. Nothing on the page scrolls horizontally at 320 px. Long values such as the GPU driver string
   wrap below their label.

### B. Stats HUD

6. When the HUD is on, it sits at the top centre, above the dock, and the dock moves down.
7. While the HUD is on, fps and ms are hidden in the dock pill and in the collapsed handle. While it
   is off, they show there as today.

### C. Redundancy removed

8. Quality has one stored value with four choices: Native, 720p60, 720p30, Data Saver. Today
   `prefs.dataSaver` and `ghostdesk.preset` are set in different panels and are both sent with the
   same offer. Existing values migrate once.
9. A quality change applies live where the host supports it, instead of asking for a reconnect.
10. Chips that repeat the selected button as a raw id (`game_720p30`, `open_physical`) are removed.
11. The Mouse button and the Virtual mouse setting become one pointer mode: trackpad with buttons,
    trackpad only, or direct touch. The dock button toggles between the last trackpad mode and
    direct touch.
12. The label "Maxxing" becomes the name of the selected quality.
13. All new and touched strings go through `web/i18n.js` in every shipped locale, and the hard-coded
    `v1.2.3` fallback is removed.

### D. Virtual gamepad (Android app only)

14. The Controller button appears only inside the Android app and only when the host reports support.
    Browsers never show it.
15. Three presets: **Xbox**, **PlayStation**, **Generic**. Default layout: left stick at lower left,
    four face buttons at lower right, two centre buttons at bottom centre. Shoulders and triggers
    sit at the left and right edges; the D-pad and right stick sit inboard of the main controls.
16. Movable components are: left stick, right stick, D-pad, face buttons, centre buttons, left
    shoulder pair, right shoulder pair. A group always moves as one unit.
17. Edit mode lets the user drag, resize, and show or hide components, then Save, Cancel, or Reset.
    Layouts are stored per preset and per orientation, stay inside the safe area, and survive
    rotation and app restart. No game input is sent in edit mode.
18. Any number of controls work at once, for example stick, trigger, and face button. Touches
    outside the components still reach the remote desktop.
19. **Xbox** appears on the Linux host as a Microsoft Xbox 360 pad (`045e:028e`), and
    **PlayStation** as a Sony DualShock 4 (`054c:09cc`), through `uinput`. The pad connects when
    the preset opens and disconnects when it closes.
20. **Generic** creates no controller. It sends the existing keyboard and mouse messages, and every
    control can be remapped. Defaults:

| Control | Default | Reason |
|---|---|---|
| Left stick | W A S D, eight directions | As requested |
| Bottom / right / left / top face button | Space / right click / left click / Enter | As requested |
| Centre buttons | Esc / Tab | Menu and inventory or scoreboard |
| Left shoulder / trigger | Q / Shift | Common ability and sprint keys |
| Right shoulder / trigger | E / Ctrl | Common interact and crouch keys |
| D-pad | Arrow keys | Menus and older games |
| Right stick | Hidden | Mouse input is absolute today, so it cannot steer a first-person camera |

21. The `.deb` installs a udev rule granting the active local user access to `/dev/uinput`. OTA
    updates cannot install it, so when access is missing the app names the problem and shows the one
    command that fixes it. Generic works without it.

### E. Visual consistency (added at approval)

22. Every viewer screen uses one spacing scale (4, 8, 12, 16, 24 px), one set of control heights,
    and one text scale, all defined in `web/tokens.css`: connection card, dock, `⋯` menu, Control
    Center, display and clipboard panels, dialogs, toasts, transfer queue, HUD, key bar, mouse
    controls, and gamepad with its edit bar.
23. Touch targets are at least 44×44 px on touch screens. Rows align to shared left and right edges,
    and no text is clipped, crowded, or overflowing at 320, 412, 844×390, and 1280 px.

## Edge cases

- **Stuck input:** all buttons release and sticks centre on disconnect, app backgrounding, rotation,
  preset change, panel opening, and a missing-update timeout.
- **Lost or reordered packets:** each update carries the full pad state and a sequence number, and
  stale updates are dropped.
- **Malformed messages:** wrong length or type is ignored; axes and buttons are bounded.
- **Several viewers:** each session owns its own pad, with a maximum of four per host.
- **Old host, new app:** the Controller button stays hidden.
- **New host, old app:** the viewer page comes from the host, so the button can appear without an
  app update. It stays hidden if the app bridge does not report gamepad support.
- **Windows host:** only Generic is offered.
- **Small or landscape screens:** defaults must not cover the dock, and must fit 640×360.
- **Corrupt saved layout:** falls back to the preset default.
- **Accessibility:** the dock, Control Center, and edit actions are labelled and usable by keyboard.

## Security

- Gamepad messages are accepted only on an established, authenticated session's data channel.
- The udev rule lets any program run by the active local user create input devices. This is the
  same access Steam-style tools and KDE Connect request, and KDE Connect already grants it on this
  machine. The rule never makes the device world-writable.

## Affected layers

- `web/`: dock, Control Center, HUD, overlay, input sender, i18n, new gamepad modules (each ≤ 500 lines).
- `linux/`: data-channel handling, new `uinput` module, status capability, `.deb` udev rule.
- `android/`: bridge capability flag and vibration.
- Docs: `features.md`, `history.md`, module contexts.

## Out of scope

- Rumble from the game, gyro, touchpad, and paddles.
- Virtual Xbox or PlayStation pads on a Windows host, which need a third-party kernel driver.
- Physical controllers paired to the phone.
- Relative mouse look.
- Any Linux packaging change from the portability study.
- Publishing a release.

## Acceptance

- `node --test tests/*.test.mjs` covers quality migration, HUD/pill exclusivity, layout save and
  reset, generic mapping, and gamepad message encoding.
- `ctest --test-dir linux/build-full --output-on-failure` covers decoding, bounds, stale updates,
  release on disconnect, and the four-pad limit without needing real `uinput`.
- The Android unit tests and debug build in `icm/_rules/11-stack-adapters.md` pass.
- Browser screenshots at 320, 412, and 1280 px show no overflow and no duplicated stats.
- Manual on this KDE neon host with the Android app: Xbox and PlayStation presets are each identified
  correctly by Steam and an SDL-based game, and leave no device behind after disconnect.
- `links.py`, `check_caps.py`, and `check_icm.py` pass.
