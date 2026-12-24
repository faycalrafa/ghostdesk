# windows — context

One job: native Win32/Direct2D remote desktop host, installer, and Linear/Obsidian Dark control panel (secondary platform).

## Public interfaces

- `windows/host/` — HTTP signaling server, capture, hardware encoding, input injection, and presets parity (`game_720p60`, `game_720p30`, `native`, `saver`).
- `windows/panel/` — native Direct2D control panel aligned with GhostDesk palette and branding.
- `windows/installer/` — compact single-file installer.

## Data and state

- Preferences, auth tokens, and peer state managed via `SettingsStore.h` / `Preferences.cpp`.

## Invariants and gotchas

- Zero Electron/WebView runtime dependencies; keep MSVC builds warning-clean.
- No references to `github.com/faycalrafa/ghostdesk` or `github.com/faycalrafa/ghostdesk`.

## Applies

- `icm/_rules/11-stack-adapters.md` — Windows build command and design tokens
