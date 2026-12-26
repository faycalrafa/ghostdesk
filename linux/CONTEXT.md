# linux — context

One job: native C11 Wayland/PipeWire remote desktop host, power/session/unlock controller, optional Hub UI, headless CLI, and `.deb` packaging.

## Public interfaces

- Binaries: `ghostdesk` (`GHOSTDESK_ENABLE_HUB_UI=ON`) and `ghostdesk-cli` (`GHOSTDESK_ENABLE_HUB_UI=OFF`).
- CLI commands: `up`, `status`, `code`, `link` (`qr` is an old alias), `stop`, `screen`, `session`, `account`, `connect`, `nearby`, `send`, `cast`, `panel` (full build only).
- HTTP API: served via `src/tailhttp/` and `src/host/` (see `icm/_rules/11-stack-adapters.md`).
- `GET /api/status` reports `gamepad: {available, reason}` (`reason`: empty, `missing` or `permission`).
- `src/host/tr_host_route.{h,c}` picks the addresses of an answer: a viewer on our LAN, or whose Tailscale path ends there, gets the LAN address first (`networkPath` `lan`). Signed-in status also reports `nearbyId`, this computer's own nearby id (empty without nearby sharing).
- `src/util/gd_service.{h,c}`: the user service `app-ghostdesk.service`: which unit a process is in, writing the unit where no package brought one, moving an enabled `ghostdesk-host.service` to it, start and stop. `up` of the installed or updated program with no option but `--no-qr` starts the service (`gd_service_wants`), `stop`, `update` and the restart after an update go through it too, and a host still in the old unit hands itself over (`gd_service_hand_over`). Uses `tr_proc` only, nothing from `host/` or `panel/`; `packaging/app-ghostdesk.service` and its copy in `gd_service.c` must stay equal.
- `src/input/tr_gamepad.{h,c}`: virtual Xbox and PlayStation pads over `uinput`, fed by data channel messages `0x20` connect, `0x21` state (17 bytes), `0x22` disconnect (`src/host/tr_host_media.c`).
- `src/nearby/`: nearby sharing. `tr_nearby.h` is its interface; messages (`_wire`), device key (`_identity`), TLS (`_tls`), limits (`_guard`), device list with its routes (`_devices`), search on Tailscale (`_tailnet`), `_receive`, `_send`, notifications (`_notify*`), file manager menu (`_menu`). Pairing: steps (`_pair`), messages (`_wire_pair`), the account (`_account`), pairing by itself (`_auto`), the passkey arithmetic (`_srp`), paired devices and settings (`_trust`), friends and the service `friend` (`_friends`), asking to control (`_access`, `_wire_access`). Service channels for later features: opening one and asking the owner (`_service`), its packets and thread (`_channel`, `tr_nearby_channel.h`), the opening message (`_wire_service`).
- Without a network: `src/nearby/tr_ble*` (hint, L2CAP, BlueZ over `sd-bus`, bridge to the device list), `tr_nearby_route.h` (route kinds and order), `tr_nearby_direct.{h,c}`; `src/services/gd_link*.c` (service `link`) over `src/util/gd_hotspot.{h,c}` (`nmcli`, `GHOSTDESK_NMCLI` replaces it). Contracts B1 to B6 in `icm/docs/nearby-services.md`. Tests `test_ble`, `test_nearby_routes`, `test_bt_services`, `test_hotspot`, `test_link`.
- `src/services/`: features on service channels, as the local hub page sees them: `gd_services` (registry, state version, waiting requests, prompts and friends), `gd_chat` (service `chat`: threads and channels; `_page` state and actions, `_store` history), and `gd_remote` (service `remote`: being controlled, with `_wire` packets and held state and the devices of `src/input/tr_uinput_remote` and `tr_gamepad`; `_page` controlling another device), and `gd_walkie` (service `walkie`: push-to-talk channels; `_room` the pure floor rules, `_channel` what a channel does, `_page` state, actions and `walkie.json`, `_sound` recording, playing and tones over `gd_audio_io` and `gd_jitter`; its test fakes the sound; `gd_voice` is Opus for it, `libopus.so.0` loaded when needed and never linked), linked in by a weak reference, and `gd_share` (service `folder`: shared folders in both directions; `_fs` safe file access, `_store` `shares.json`, levels and what is never shared, `_visit` another device's folders, `_page` state and actions), and `gd_cast` (service `cast`: casting to devices and opening their casts in the browser, the headless build printing the address; `_link` channels and the server's callbacks, `_page` state and actions, `_http` the temporary server over `_source`, `_hls`, `_cache` and `_net`; `src/cli_cast.c` is `ghostdesk cast`; `gd_share_serve` casts a shared file to the device that asks `play`, through weak `gd_cast_play_fd`; not tried on a device); uses `nearby`, `tr_json`, `util` and `tr_settings`, never `panel`. `src/host/tr_host_hub.{h,c}` serves `/api/hub/*`, `/hub/*` and, to a browser of this computer, the page's static files (`.js .css .json .svg .png`).
- `src/mdns/tr_mdns_browse.{h,c}` finds other devices; `src/host/tr_host_nearby*.c` serves `/api/nearby*`; `src/cli_nearby*.c` holds both commands; in `src/panel/`, `tr_panel_nearby*.c` and `tr_panel_drop.c` are the list, prompt and drop, `tr_panel_rows*.c` the one device list, `tr_panel_account*.c` the setup and settings sheets, `tr_panel_typing.c` text input, `tr_panel_ghost.c` the still mascot (empty list, update sheet; its 20 fps timer is in `tr_panel_runtime.c`).
- `packaging/60-ghostdesk-uinput.rules`: installed by both `.deb` variants; `postinst` loads `uinput` and reloads udev.
- Tests in `tests/`, run with CTest; gamepad cases in `test_gamepad.c` and `test_host_media_wire.c`; nearby sharing in `test_nearby*.c`, `test_mdns_browse.c`, `test_panel_nearby.c`, `test_panel_rows.c`, `test_panel_account.c` and `test_host_grants.c`.

## Data and state

- Runtime config & tokens under `~/.config/ghostdesk/`.
- `~/.config/ghostdesk/nearby-key.pem` (0600) is this computer's private key for nearby sharing: a secret that never leaves the machine. Deleting it gives the computer a new device code. `nearby.json` holds `who` (damaged means `nobody`) and `setupDone`, `nearby-devices.json` the paired and removed devices, `nearby-friends.json` (0600) the accepted friends, and `nearby-account.json` the username, secret and verifier, never the passkey. While the file `nearby-bluetooth-off` exists, Bluetooth is switched off in GhostDesk. `link-restore.json` puts the earlier Wi-Fi back after a crash. `walkie.json` (0600) holds the walkie-talkie switch and callsign; voice is never stored. `chat/` (0700) holds one `<device id>.jsonl` (0600) of messages per device, the newest 1 000, and `chat.json` the accepted and blocked devices and their names. The secret lets its holder pair as one of your devices and so control them: keep it private.
- `shares.json` (0600) holds the shared folders, their level and the ticked devices; a damaged file shares nothing. Every path from another device goes through `gd_share_fs` (`openat2` beneath the share, no links, ordinary files and folders only) and level and tick are checked at each request: never open a share's file any other way. Disk work of the sharing side (`gd_share_serve.c`) holds only the device's own `io` lock: take `io` before the service's lock, never after it, and check the level again before content is sent; a running delete asks too. A camera's size changes without the `av` lock. `/`, the home folder, the settings, `~/.ssh`, `~/.gnupg` (and anything inside or above those), `/proc`, `/sys` and `/dev` are never shared.
- `src/session/` manages KDE/Wayland DPMS, lid-switch inhibit, PAM lock detection/unlock, and isolated headless Wayland sessions.
- `src/session/tr_session_env.c`: a host without a working `WAYLAND_DISPLAY` takes it from the systemd user session and re-executes itself when idle. Never `setenv` while threads run.
- KDE asks once: `ghostdesk authorize` has the service ask (`POST /api/portal/authorize`, this computer only, `host/tr_host_portal.c`), so the desktop files the permission under `ghostdesk`; `--preapprove` or a yes at the terminal adds it to KDE's `kde-authorized` store. A saved portal token is deleted only when `Start` answers 2 (`tr_portal_after_failure`).
- `src/encoder/` caches preferred GPU backend (VA-API/NVENC/SW) at startup.

## Invariants and gotchas

- `ghostdesk-cli` must never compile `src/panel/*.c` or link Cairo/Pango/GTK/Qt.
- PipeWire DMA-BUF stays enabled even with `show_cursor` for zero-copy 720p30/60 Radeon/Intel encoding.
- `POST /api/session/unlock` must verify auth + Origin + rate limit + `explicit_bzero()` password buffers.

- Bluetooth: never power an adapter on unasked; anything that needs a fast route must be refused over Bluetooth by the receiver too. A Wi-Fi passphrase goes to `nmcli` through a 0600 file, never argv or a log.
- One pad per session, four at most; held controls are released after 1 s without updates and on disconnect.
- Nearby sharing accepts strangers on port 7445, which is closed while hidden: keep it apart from remote control, and `/api/nearby*` for local callers only. It does not start with `up --direct`.
- A paired device sends files and gets control without asking; others only after `Accept` or `Allow`. Access grants (`host/tr_host_grants.c`) are in memory and bound to device and address. Trust belongs to the device's key, never its name, username or address.
- `/api/hub/*` (the local hub) needs the local key or the `gd_hub` cookie, a `Host` of `127.0.0.1` or `localhost`, a loopback peer, no proxy header, and on POST the same `Origin`; never on the direct listener. Tailscale Serve arrives over loopback: the header checks are what stop it. Tickets and cookies live in memory only.
- Passkeys travel only in the bodies of `/api/nearby/account` on loopback. Wipe them after use and never log them; `tailhttp` and `tr_json.c` wipe request bodies, the receive buffer and parsed strings before freeing them. `src/nearby/` and the Android code must agree on every byte: `tests/fixtures/nearby-pairing.json`.
- On screen, a pairing request never replaces another one, and buttons ignore clicks for 500 ms after a sheet changed by itself.
- A nearby connection counts as Tailscale only when it arrives at, or leaves from, this computer's own Tailscale address (`tr_nearby_is_tailnet`); everything else from 100.64.0.0/10 is refused.
- The file manager menu lives under `$XDG_DATA_HOME` (`~/.local/share`): `kio/servicemenus/ghostdesk-send.desktop`, and `Send to GhostDesk/` in the `scripts` folders of `nautilus` and `nemo`. Names from other devices are only labels there; commands use the device code. A test host writes it only with `XDG_DATA_HOME` set: point that at a scratch folder.
- `test_mdns` fails while GhostDesk runs on the same machine; run it in an isolated network namespace. `scripts/build-local-deb.sh` stops at that test for the same reason.
- `src/capture/tr_frame_pacer.h` decides when a frame goes out in both capture paths: exact rate when the viewer asks for `steady` or uses an old 720p preset (last frame repeated), a maximum otherwise. Never call `on_frame` around it.

## Applies

- `icm/_rules/05-security-and-secrets.md` — auth and PAM handling
- `icm/_rules/11-stack-adapters.md` — build commands, ports, and `.deb` targets

## Deep docs

- `linux/README.md` — compositor support matrix and build instructions
