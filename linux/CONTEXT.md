# linux — context

One job: native C11 Wayland/PipeWire remote desktop host, power/session/unlock controller, optional Hub UI, headless CLI, and `.deb` packaging.

## Public interfaces

- Binaries: `ghostdesk` (`GHOSTDESK_ENABLE_HUB_UI=ON`) and `ghostdesk-cli` (`GHOSTDESK_ENABLE_HUB_UI=OFF`).
- CLI commands: `up`, `status`, `qr`, `stop`, `screen`, `session`, `panel` (full build only).
- HTTP API: served via `src/tailhttp/` and `src/host/` (see `icm/_rules/11-stack-adapters.md`).
- `GET /api/status` reports `gamepad: {available, reason}` (`reason`: empty, `missing` or `permission`).
- `src/input/tr_gamepad.{h,c}`: virtual Xbox and PlayStation pads over `uinput`, fed by data channel messages `0x20` connect, `0x21` state (17 bytes), `0x22` disconnect (`src/host/tr_host_media.c`).
- `packaging/60-ghostdesk-uinput.rules`: installed by both `.deb` variants; `postinst` loads `uinput` and reloads udev.
- Tests in `tests/`, run with CTest; gamepad cases in `test_gamepad.c` and `test_host_media_wire.c`.

## Data and state

- Runtime config & tokens under `~/.config/ghostdesk/`.
- `src/session/` manages KDE/Wayland DPMS, lid-switch inhibit, PAM lock detection/unlock, and isolated headless Wayland sessions.
- `src/encoder/` caches preferred GPU backend (VA-API/NVENC/SW) at startup.

## Invariants and gotchas

- `ghostdesk-cli` must never compile `src/panel/*.c` or link Cairo/Pango/GTK/Qt.
- PipeWire DMA-BUF stays enabled even with `show_cursor` for zero-copy 720p30/60 Radeon/Intel encoding.
- `POST /api/session/unlock` must verify auth + Origin + rate limit + `explicit_bzero()` password buffers.

- One pad per session, four at most; held controls are released after 1 s without updates and on disconnect.
- `test_mdns` fails while GhostDesk runs on the same machine; run it in an isolated network namespace. `scripts/build-local-deb.sh` stops at that test for the same reason.
- `src/capture/tr_frame_pacer.h` decides when a frame goes out in both capture paths: exact rate for 720p30/60 (last frame repeated), a maximum otherwise. Never call `on_frame` around it.

## Applies

- `icm/_rules/05-security-and-secrets.md` — auth and PAM handling
- `icm/_rules/11-stack-adapters.md` — build commands, ports, and `.deb` targets

## Deep docs

- `linux/README.md` — compositor support matrix and build instructions
