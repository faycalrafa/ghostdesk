# linux — context

One job: native C11 Wayland/PipeWire remote desktop host, power/session/unlock controller, optional Hub UI, headless CLI, and `.deb` packaging.

## Public interfaces

- Binaries: `ghostdesk` (`GHOSTDESK_ENABLE_HUB_UI=ON`) and `ghostdesk-cli` (`GHOSTDESK_ENABLE_HUB_UI=OFF`).
- CLI commands: `up`, `status`, `qr`, `stop`, `screen`, `session`, `panel` (full build only).
- HTTP API: served via `src/tailhttp/` and `src/host/` (see `icm/_rules/11-stack-adapters.md`).

## Data and state

- Runtime config & tokens under `~/.config/ghostdesk/`.
- `src/session/` manages KDE/Wayland DPMS, lid-switch inhibit, PAM lock detection/unlock, and isolated headless Wayland sessions.
- `src/encoder/` caches preferred GPU backend (VA-API/NVENC/SW) at startup.

## Invariants and gotchas

- `ghostdesk-cli` must never compile `src/panel/*.c` or link Cairo/Pango/GTK/Qt.
- PipeWire DMA-BUF stays enabled even with `show_cursor` for zero-copy 720p30/60 Radeon/Intel encoding.
- `POST /api/session/unlock` must verify auth + Origin + rate limit + `explicit_bzero()` password buffers.

## Applies

- `icm/_rules/05-security-and-secrets.md` — auth and PAM handling
- `icm/_rules/11-stack-adapters.md` — build commands, ports, and `.deb` targets

## Deep docs

- `linux/README.md` — compositor support matrix and build instructions
