# Master plan — one account, one device list

- Run slug: `one-account-one-list`
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: approved by the owner on 2026-12-25, including commit and push to main; no release tag, no physical Android testing

## Goal

One pairing, made by itself from the same username and passkey, that covers files and remote control; one row per device, grouped by
username; everybody else asks each time.

## Inputs read

- `AGENTS.md`, `linux/CONTEXT.md`, `android/CONTEXT.md`, `icm/_rules/` 01, 02, 03, 05, 07, 11, 12; archived run `2026-12-25-nearby-pairing`
- `linux/src/nearby/` (`tr_nearby*.{h,c}` for engine, trust, wire, pair, receive, devices, notify), `linux/src/host/tr_host_{http,offer,status,nearby,nearby_pair}.c`,
  `tr_host.c`, `linux/src/cli_nearby_pair.c`, `linux/src/panel/tr_panel_{nearby,nearby_view,pairing,pairing_state,layout,render,state}.c`, `linux/CMakeLists.txt`
- `android/.../nearby/` (`NearbyHub`, `NearbyPairer`, `NearbyTrust`, `NearbyWire*`, `NearbyDiscovery`, `NearbyTailnet`, `NearbyReceive`),
  `data/{Models,MachineRepository,HostApiClient,SettingsRepository}`, `ui/hub/*`, `ui/nearby/*`, `ui/share/*`, `ui/viewer/*`, `AppNav.kt`

## Contract additions

Frames, TLS, SRP arithmetic and limits stay as in `icm/_rules/11-stack-adapters.md`. Unknown fields are ignored, as today.

**Username.** 2 to 32 code points and at most 63 bytes after trimming spaces (U+0020) at both ends; no control characters, none of
U+0300–U+036F. *Folded* form: ASCII `A`–`Z` lowered, all else unchanged. Two usernames are equal when their folded forms are. Error:
`A username needs 2 to 32 characters.`

**Passkey.** A new one: 8 to 64 code points, otherwise the existing rules and the existing check for easy ones. Error: `A passkey needs 8 to 64 characters.`

**Account secret.** `S` = lowercase hex of PBKDF2-HMAC-SHA256(passkey NFC UTF-8, salt = `"ghostdesk-account|"` + folded username UTF-8,
600000 rounds, 32 bytes). `S` (64 characters) takes the place of the passkey in the existing SRP code, on both sides. The verifier is made
from `S` with a random 16-byte salt.

**`user` field.** Optional string in the mDNS TXT record (`user=`), `hello` (both ways), `offer`, `pair` and `connect`. An invalid one counts as
absent and never spoils the message. Left out without an account; in announcements also unless `who` is `everyone`.

**Pairing.** `{"v":1,"type":"pair","method":"account","name","device","user","a"}`, then `challenge`, `proof`, `paired` exactly as `passkey`
today. Refusals: `nopasskey` (no account), `passkey` (wrong), `limit`, `busy`, `hidden` (also for a removed device). The methods `compare` and
`passkey` are answered with `refuse` / `hidden`. An answer `invalid` to the first message means `version`.

**Unpairing.** `{"v":1,"type":"unpair"}`. The receiver forgets the device that owns the connection's key, if paired, ends its permission
and answers `{"type":"done","saved":0}`. Best effort: sent to listed devices, no retry.

**Connecting.** `{"v":1,"type":"connect","name","device","user"}`. Computers answer
`{"type":"access","port":N,"token":"<64 hex>","url":"https://…"}` or `refuse` (`declined`, `timeout`, `busy`, `limit`, `hidden`,
`unavailable`, `invalid`). `unavailable` is a new reason. On a local connection `port` and `token` are there, and `url` only when Tailscale Serve runs. On a Tailscale
connection only `url`. The asker opens `http://<address of this connection>:<port>/t/<token>`, or `url`, which must match
`https://<labels>.ts.net[:port]` with nothing after it. Paired: answered at once. Others: after the owner's `Allow`, 60 s. Phones refuse with `invalid`.

**Automatic pairing.** Candidates: listed, unpaired, not removed, `user` equal to ours, not failed under this account. One at a time, checked on every change
of the list, of the account, and every 5 s while there are candidates. The device with the smaller id asks at once, the other after it has seen the
candidate for 15 s. After `busy` again in 5 s; after `unreachable`, `connection` before our proof, `timeout` before our proof or `hidden` in 60 s, doubled up to
15 min; after `passkey`, `nopasskey`, `identity`, `version`, or any end other than success once our proof was sent, not again until the account changes or the
program restarts. Each attempt in either direction runs inside the one `passkey_pause`; as the asker it counts as failed once our proof was
sent and no right answer came. During a pause nothing is asked.

**Local routes** (`/api/nearby*`, local callers only). GET adds `"account":{"user"}|null`, `"suggestedUser"`, `"setupDone":bool`; on each device `user`, `address`,
`tailnetAddress`, `mismatch` (same username, failed as `passkey`), `removed`; `user` on `pairedDevices` and `transfers`; `"access":[{id,peerId,code,name,user,type,incoming,state,reason,url}]`
with states `waiting`, `granted`, `refused`, `failed`. It drops `passkey` and `pairing.number`.
POST `/account` `{user,passkey}`, or `{user:null}` to remove it, or `{later:true}`; `/pair` `{id}` (`Pair again`); `/connect` `{id}` → `{access}`; `/access-answer` `{access,accept}`; `/access-cancel` `{access}`.
`/pair-answer` and `/passkey` go away. `/unpair`, `/who`, `/send`, `/answer`, `/cancel`, `/visible` stay. `GET /api/status` for local callers adds `deviceId` to each session and `direct.accessOnly`.

**Files.** Linux: `nearby-account.json` `{user,secret,salt,verifier}`, `nearby-devices.json` `{paired:[{id,name,user,type,since}],removed:[id]}`, and `setupDone` beside `who` in
`nearby.json`; mode 0600, atomic. Android: `account.json` and `devices.json` with the same content in `noBackupFilesDir/nearby`, `setupDone` in `settings.json`.
The 1.9 files `nearby-paired.json`, `nearby-passkey.json`, `paired.json`, `passkey.json` are never read, and deleted once an account is saved.
At most 64 paired and 64 removed devices; the oldest removed one falls out.

**Permissions ("grants").** 32 random bytes as hex. Bound to device id and IPv4 address. Paired: ends 24 h after its last use. Others: 120 s without a request while no
session of it is open, and 12 h in all. Compared in constant time. Ended by removal, account change and shutdown. Memory only.

## Slice checklist

Five slices instead of the usual ten or so, because the owner asked for fewer runs: each is one side and one concern, but larger than
`icm/_rules/02-auto-plan.md` §3 suggests. The security review is part of `04-verify`.

- [x] Slice 1 — Linux engine: account and access
- [x] Slice 2 — Linux host, commands, notifications
- [x] Slice 3 — Linux panel: setup, one list
- [x] Slice 4 — Android engine
- [x] Slice 5 — Android screens, docs, version

Verification **L** (may run side by side), passes on `100% tests passed` and `"ok": true`:

```bash
cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -j8 -E '^test_mdns$' < /dev/null
```

```bash
cmake -S linux -B linux/build-headless -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF && cmake --build linux/build-headless && python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli
```

Verification **A**, passes on `BUILD SUCCESSFUL`:

```bash
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:assembleDebug)
```

Verification **I**, passes when all exit 0:

```bash
python3 -I icm/_tools/links.py && python3 -I icm/_tools/check_caps.py && python3 -I icm/_tools/check_icm.py
```

**Caps** for all slices: C files under 450 lines, Kotlin under 350, tests under 500, split by topic; files with a `cap-exception` header may grow by at most 40 lines.
**Rollback** for all: `git checkout --` the edited files and delete the created ones. Slices 1 and 2 also run their new tests under ASan/UBSan and TSan.

## Slice 1 — Linux engine: account and access

Adds the new behaviour beside the old number and passkey methods, which slice 2 removes, so every caller still builds.

| Path | Action | Symbols |
|---|---|---|
| `linux/src/nearby/tr_nearby_account.{h,c}` | create | `tr_nearby_account_t {char user[64]; char secret[65]; tr_nearby_verifier_t verifier;}`, `tr_nearby_user_clean(in, out[64])`, `tr_nearby_user_equal`, `tr_nearby_account_problem(user, passkey)`, `tr_nearby_account_make`, JSON read and write |
| `linux/src/nearby/tr_nearby_trust.{h,c}` | edit | `user` in `tr_nearby_paired_t`; new files and format; `tr_nearby_trust_account`, `_set_account`, `_setup_done`, `_set_setup_done`, `_removed`, `_allow` |
| `linux/src/nearby/tr_nearby_wire.{h,c}`, `tr_nearby_wire_pair.c`, new `tr_nearby_wire_access.c` | edit, create | `user` in hello, offer and pair ask; `TR_NEARBY_MESSAGE_CONNECT`, `_UNPAIR`; `tr_nearby_connect_{build,parse}`, `tr_nearby_access_{build,parse}`; reason `unavailable`; method `account` |
| `linux/src/nearby/tr_nearby_auto.c` | create | `tr_nearby_auto_main`, `tr_nearby_auto_wake`, pure `tr_nearby_auto_next(candidates, count, own_id, now)` |
| `linux/src/nearby/tr_nearby_access.c` | create | `tr_nearby_connect`, `tr_nearby_access_asked`, `tr_nearby_access_answer`, `tr_nearby_access_cancel`, `tr_nearby_accesses` |
| `linux/src/nearby/tr_nearby.{h,c}`, `tr_nearby_pair_ask.c`, `tr_nearby_pair_asked.c`, `tr_nearby_receive.c`, `tr_nearby_send.c`, `tr_nearby_devices.c`, `tr_nearby_tailnet.c`, `linux/src/mdns/tr_mdns_browse.{h,c}` | edit | `user` in `tr_nearby_device_t`, `tr_nearby_transfer_t`, `tr_nearby_pairing_t`, `tr_mdns_found_t`; device `address`, `tailnet_address`, `mismatch`, `removed`; `tr_nearby_unpair`, `tr_nearby_set_account`, `tr_nearby_device_at` |
| `linux/src/mdns/tr_mdns.h` | edit (added 2026-12-25 after slice 1 stopped: the announcement had room for 4 TXT entries only) | `TR_MDNS_TXT_MAX` 4 → 5 |
| `linux/tests/test_nearby_account.c`, `test_nearby_access.c`, `test_nearby_auto.c`, existing nearby tests, `linux/CMakeLists.txt`, `.blocks/pairing-vectors.py`, `tests/fixtures/nearby-pairing.json` | create, edit | cases in 6 |

1. **Account.** `tr_nearby_trust_set_account(trust, account or NULL)` writes the account and an empty device list as one change (devices first; when
   the second write fails, the old list is written back and false returned), then deletes the 1.9 files. Derivation happens before the lock is taken. `secret` and passkey copies are wiped with
   `OPENSSL_cleanse`. A damaged account file is set aside as `.damaged`; there is then no account, `setupDone` counts as false and the device list as empty.
2. **Removal.** `tr_nearby_unpair(n, id)` takes the device off the list, puts it into `removed`, wakes nobody else, and sends `unpair` from a worker if it is listed.
   `tr_nearby_set_account` sends `unpair` to every listed paired device after saving. A received `unpair` drops the device without marking it removed. Both call the new
   config callback `on_unpaired(user, id)`. `tr_nearby_trust_admit` refuses removed ids with `TR_NEARBY_NOT_WELCOME`; `tr_nearby_trust_allow(id)` clears the mark.
3. **Automatic pairing.** A worker with its own eventfd follows the contract. It starts `tr_nearby_pair_account(n, id)`, which shares `job_t` in
   `tr_nearby_pair_ask.c`, with `S` read under the trust lock. `asked_passkey` serves both methods, choosing the verifier by method. `job_t` gets `bool proof_sent`, set just before the proof is written.
   `tr_nearby_pairing_t.automatic` is true for these, so that failures are never shown to people.
4. **Access.** Up to 8 entries, at most 1 incoming waiting per device and address and 3 in all, sharing `busy_locked` counting with file requests. Asked side:
   refuse as offers do (`hidden`, `limit`, `busy`), a stranger waits for `tr_nearby_access_answer` up to `answer_timeout_ms`, and any byte from the asker or a closed connection withdraws
   the request. Refusal, timeout and withdrawal are strikes. Then the config callback
   `bool (*grant)(void *user, const tr_nearby_access_ask_t *ask, tr_nearby_access_grant_t *out)` with `ask` = `{id, name, user, type, addr, via_tailnet, paired}` and
   `out` = `{port, token, url}`; false or a missing callback gives `unavailable`. Trust is read again right before calling it.
   Asking side: runs on a worker via `tr_nearby_reach`, accepts only computers, and stores the finished URL. `on_access(user, access)` reports each state.
5. **Names.** `tr_nearby_transfer_add` keeps the stored name and user of a paired device and the claimed ones otherwise. `tr_nearby_device_at(n, ip, out_id)` is true only when exactly one listed device has that address.
6. **Tests.** Account: username rules, folding, 7/8/64/65 characters, fixture values for `S` made by the block from the standard library, damaged files, 1.9 files
   ignored then deleted. Auto (pure function and two real instances): pairs without a call, smaller id asks, other passkey tried once, false server that knows no passkey gets one guess and counts, drop after the proof
   counts, five failures pause both directions, three devices, removed device stays away until `tr_nearby_trust_allow`, account change unpairs both sides, no account means no attempt. Access: paired at once, stranger allowed, refused,
   timed out, withdrawn, blocked after three, unpaired while waiting, no callback, phone as asker, URLs that must be rejected (`http:`, other domain, `user@`, path, `evil.ts.net.example`). Wire: `user` missing, invalid and of 63 bytes; 10,000 random frames.

**Do not touch** — `linux/src/host/`, `linux/src/cli_*`, `linux/src/panel/`, `tr_nearby_notify*`: they keep compiling unchanged, with new struct fields and callbacks unset.
**Layers** — `nearby` may use `mdns`, `transfer`, `tr_json`, `tr_settings`, OpenSSL; never `host`, `tailhttp` or `panel`.
**Verification** — L. **Context Sync** — none yet (slice 5).

## Slice 2 — Linux host, commands, notifications

| Path | Action | Symbols |
|---|---|---|
| `linux/src/host/tr_host_grants.{h,c}` | create | `tr_host_grants_t`, `tr_host_grants_{init,issue,check,used,forget,forget_all,expire,count}`; own lock, clock passed in, no other host type |
| `linux/src/host/tr_host_access.c` | create | `tr_host_access_grant` (the callback), `tr_host_access_revoke(host, device_id or NULL)`, `tr_host_access_tick(host)`, `tr_host_access_listener(host, out_port)` |
| `linux/src/host/tr_host_http.c`, `tr_host_internal.h`, `tr_host.c`, `tr_host_offer.c`, `tr_host_status.c` | edit | cookie, `/t/` and `/api/auth` checks; `direct_access_only`, `grants`; `tr_session_t.device_id`; `tr_host_handle_offer(…, const char *device_id)` |
| `linux/src/host/tr_host_nearby.c`, `tr_host_nearby_pair.c`, `tr_host_nearby_internal.h`, new `tr_host_nearby_access.c` | edit, create | routes and fields of the contract |
| `linux/src/nearby/tr_nearby_notify.{h,c}`, `tr_nearby_notify_pair.c`, new `tr_nearby_notify_access.c`, `tr_nearby_text.{h,c}`, `tr_nearby_menu.c` | edit, create | texts below; `tr_nearby_person(user, name, out)`; actions `access_answer` |
| `linux/src/cli_nearby.{h,c}`, `cli_nearby_pair.c`, new `cli_account.c`, `cli_commands.h`, `main.c` | edit, create | commands below |
| `linux/src/nearby/tr_nearby_number.{h,c}`, compare steps in `tr_nearby_pair*.c` and `tr_nearby_wire_pair.c`, `number_pause`, `tr_nearby_trust_set_passkey`, `tr_nearby_pair_answer` | delete | `TR_NEARBY_HASH_LEN` moves to `tr_nearby_srp.h` |
| `linux/tests/test_host_grants.c`, `test_host_nearby.c`, `test_peers_auth.c`, `test_nearby_{notify,routes,pairing,pairing_owner,relay,wire,srp,trust,menu}.c`, `linux/CMakeLists.txt`, `.blocks/{nearby-e2e,pairing-vectors}.py`, `.blocks/INDEX.md`, fixture | create, edit | cases in 6 |

1. **Requests.** On the direct port, wherever the QR token is compared, a grant for `req->peer_ip` is accepted too, and the QR token is refused while `direct_access_only`. A valid
   grant sets the cookie to itself, never to the QR token. `direct_auth_gen` is read before the grant is checked. A wrong token counts as a failure as today.
2. **Offers.** The device id of the grant goes into `tr_session_t.device_id`. Where the offer is published, under `host->mu`, the grant is checked again; if it is gone, the
   answer is the existing 401. `tr_host_access_revoke` forgets the grants, raises `direct_auth_gen`, detaches the sessions with that `device_id` using `tr_host_detach_session_locked`, and tears them down outside the
   lock in the order used by `handle_direct_control`. `on_unpaired` calls it. Disconnecting a stranger's session in the panel (`DELETE /api/sessions/<id>`) also forgets their grant.
3. **Port.** `tr_host_access_listener` returns the open direct port, or starts one on `direct_port` under `direct_ctrl_mu` with `direct_access_only = true` and nothing saved. `was_enabled` and `enabled` in
   `handle_direct_control`, and `dn_enabled` in `tr_host_status.c`, mean `direct_http && !direct_access_only`. Turning Direct Network on takes over a listener on the same port; turning it off
   forgets all grants. `tr_host_sync_direct_mdns` announces only when not access-only. `tr_host_access_tick`, called from `reaper_thread_main`, expires grants and closes an access-only listener without grants or sessions.
   A port that cannot be opened gives `unavailable`. Over Tailscale only `host->ts.url` is given, when Serve runs.
4. **Sessions in status.** `deviceId` is the grant's, or else what `tr_nearby_device_at` says about `owner`, or `""`. The second is for display only.
5. **Texts.** `tr_nearby_person`: `Karim · Pixel 8`, or only the device name; both parts through `tr_nearby_display_name`, and `·` inside them becomes a space. Files: summary `<person> wants to send 3 files` (or `1 file`), body
   `holiday.zip and 2 more · 24.1 MB`, then `Device code …`. Control: summary `<person> wants to control this computer`, body `They see the screen and use mouse and keyboard until you disconnect them.`, then the code; buttons `Allow` and `Refuse`.
   For an unpaired device with our username both add `Uses your username, but is not one of your devices.` Paired: `<device> is now one of your devices`, body `It can send files and control this computer.`, button `Remove`. Pause: `Several devices
   tried a wrong passkey. Automatic pairing is paused.` Commands: `ghostdesk account`, `account set <username>` (passkey twice, without echo, or from standard input), `account remove`, `ghostdesk connect <name or code>` (waits, prints
   the address, opens it with `xdg-open` when a display is there), `nearby accept|refuse` also for control, `nearby pair <name or code>` for `Pair again`. `nearby passkey` prints `Use: ghostdesk account set <username>` and exits 2.
   The lists of the commands and the file manager menu show own devices first, others as `<person>`.
6. **Tests.** Grants: right, wrong and other address, expiry of both kinds, open session keeps it, removal, 64 at once with the oldest unused replaced. HTTP: grant opens page and API, QR token refused while access-only, grant
   after revoke gives 401, offer in flight when revoked. e2e, replacing the scenarios for number and typed passkey: two hosts with one account pair without a command, direct file, `connect` gives an address whose `/api/status` answers 200, removal
   makes the same address 401, `nearby pair` heals it; two accounts: file with accept, control refused and allowed, texts with the username; every new route refuses non-local callers; passkey and secret never in `host.log`.
   `--android` is adapted in slice 4 and not run here.

**Do not touch** — `linux/src/panel/`, `POST /api/session/unlock`, Tailscale checks in `host_handle_request`. **Verification** — L.

## Slice 3 — Linux panel: setup, one list

| Path | Action | Symbols |
|---|---|---|
| `linux/src/panel/tr_panel_rows.{h,c}` | create | `tr_panel_row_t {kind, label[80], nearby, session, peer, y, h}`, `tr_panel_rows_build(st)`, `tr_panel_row_rect(l, st, i, scroll)`, `tr_panel_rows_height(st)` |
| `linux/src/panel/tr_panel_rows_view.c` | create | drawing and hit test of all rows, taken out of `tr_panel_render.c`, `tr_panel_layout.c` and `tr_panel_nearby_view.c` |
| `linux/src/panel/tr_panel_{state.h,state.c,layout.c,render.c,view.h,runtime.c,actions.c,events.c,peers.c,drop.c}`, `tr_panel_nearby.{h,c}`, `tr_panel_nearby_view.c` | edit | `st->rows[]`, `device_id` of a session, fields of the contract, `TR_HIT_NEARBY_CONNECT`, `_ACCESS_ALLOW`, `_ACCESS_REFUSE` |
| `linux/src/panel/tr_panel_pairing{.h,.c,_state.c,_view.c}` → `tr_panel_account{.h,.c,_state.c,_view.c}` | rename, edit | sheets `SETUP` and `SETTINGS`; `PAIR`, `PEER_PASSKEY`, `OWN_PASSKEY` go away |
| `linux/tests/test_panel_rows.c`, `test_panel_nearby.c`, `test_panel_pairing.c` → `test_panel_account.c`, `linux/CMakeLists.txt` | create, edit | cases in 5 |

1. **Rows.** `tr_panel_rows_build` runs after every merge and is the only place that decides what is one device. Order: requests for control, requests for files, `My devices`, one heading per other username (alphabetical, folded), `Other devices`
   (no username, sessions that belong to no listed device, Tailscale computers that are not listed). Headings are 26 px high and appear only when there are at least two groups or an account; other rows stay `TR_PEER_ROW_H`. A session joins
   the device with its `device_id`, a Tailscale peer the device with `tailnetAddress` equal to its `ipv4`. A running transfer is shown in its device's row; one whose device is not listed gets its own. An offline paired device appears only while it has a session.
   Hits keep carrying the index into `nearby`, `connected_sessions` or `peers`, so the existing actions stay.
2. **A device's row.** Name, then one line, the first that applies: session (`Controlling this computer · 1920x1200 · 60fps`, `Disconnect`), transfer (`Receiving 42% · concert.mp4`, `Cancel`), own computer (`Ready · Drop files here`, `Connect`), own phone
   (`Ready · Drop files here`), other computer (`Files need their OK · Drop files here`, `Ask to connect`), other phone (the same, no button), with `mismatch` `Your username, but another passkey`, with `removed` `Removed`, `Pair again`. With a session and a transfer the
   session wins and the percentage is added to its line. The encoder name and the code move out of the row; the code stays in requests and in the settings.
3. **Connect.** `TR_HIT_NEARBY_CONNECT` posts `/api/nearby/connect`; the row says `Asking…`; when the entry in `access` is `granted`, the panel opens `url` once with `launch_peer_url`, made non-static in `tr_panel_peer_actions.c`. Refused or failed: a toast
   with the sentence of `tr_nearby_text`. The existing 500 ms protection against early clicks covers `Allow` and `Accept`.
4. **Setup sheet.** Opens by itself when the host answers, `setupDone` is false and no other sheet is open. Title `Set up your devices`, text `Use the same username and passkey on each of your devices. They pair by themselves.`, fields `Username` (filled with
   `suggestedUser`), `Passkey`, `Repeat passkey`, buttons `Later` and `Save`; Tab and click change the field, Enter goes on, Escape is `Later`. Typed text stays in `tr_wl_panel_t` and is wiped as today; only the username is drawn as text. The settings sheet has `Username and passkey`
   (`Change`, `Remove`), who can reach this computer, and `My devices` with `Remove`. Changing says `This unpairs your devices until they have the new passkey too.` The line above the list keeps this computer's code, and `Paired devices` becomes `Account`.
5. **Tests.** The case of the screenshot gives exactly one row for the phone with session and `Disconnect`; every combination of session, transfer, Tailscale peer, own or other, phone or computer gives one row; two phones behind one address are not joined; grouping and headings;
   scroll height with headings; drop on every kind of row; setup opens once, not after `Later`, not over another sheet; passkeys never in `tr_panel_state_t`; fuzz run as today.
6. **Look at it.** Render the preview state at 420 and 700 px width in dark and light, open the pictures, and fix cut or overlapping text.

**Do not touch** — Direct Network card, QR code, update sheet. **Verification** — L.

## Slice 4 — Android engine

Paths below `android/app/src/main/java/com/ghostdesk/android/`.

| Path | Action | Symbols |
|---|---|---|
| `nearby/NearbyAccount.kt` | create | `NearbyAccount(user, secret, verifier)`, `nearbyUser(text)`, `nearbySameUser(a, b)`, `nearbyAccountProblem(user, passkey)`, `NearbyAccount.make` |
| `nearby/NearbyTrust.kt`, `NearbyWire.kt`, `NearbyWirePair.kt`, new `NearbyWireAccess.kt` | edit, create | same files, messages and rules as Linux |
| `nearby/NearbyAuto.kt` | create | `NearbyAuto.next(candidates, ownId, now)` (pure) and its timer on the hub's worker |
| `nearby/NearbyAccess.kt` | create | `NearbyAccess(id, device, state, reason, url, token)`, `requestAccess(…)`; asking side only |
| `nearby/NearbyPairer.kt`, `NearbyHub.kt`, `NearbyReceive.kt`, `NearbyDiscovery.kt`, `NearbyTailnet.kt`, `NearbyTransfer.kt`, `NearbyNotifications.kt`, `NearbyPairing.kt`, `NearbyNames.kt` | edit | `user` everywhere; `account`, `access` flows; `setAccount`, `connect`, `cancelConnect`, `pairAgain`, `unpair` |
| `data/Models.kt`, `data/MachineRepository.kt` | edit | `SavedMachine.deviceId = ""`, `tailnetUrl = ""`; `MachineRepository.link(id, deviceId, tailnetUrl)`; `AppSettings.setupDone = false` |
| `src/sharedTest`, `src/test`, `.blocks/nearby-e2e.py` (`android_pairing`, `android`) | edit, create | cases in 5 |

1. Port of slice 1, with the same fixture. The derivation runs off the main thread. NFC is applied to username and passkey before every check.
2. The hub runs `NearbyAuto` while it runs at all, so with `Receive in the background` also when the app is closed. `savedTailnetHosts` also returns the hosts of `tailnetUrl`.
3. `connect(device)` uses `reach`, checks the answer as in the contract, and gives `NearbyAccess` with `GRANTED`, `url` (`http://<address>:<port>` or the Tailscale address) and `token`. It refuses phones before asking. Notifications use the texts of slice 2; asking for control never appears on a phone.
4. The number method and the typed passkey are removed from the engine, with `NearbyNumber.kt`. `PairingFlow`, `PairingDialog.kt` and `PasskeyDialog.kt` are reduced to what still compiles against the hub; slice 5 replaces them.
5. Tests: the cases of slice 1 on the Kotlin side; interop through the block: Android and Linux with one account pair in both directions of asking, a direct file each way, `connect` gives a token that opens `/api/status`, and removal ends it; other passkey; stranger allowed and refused.

**Do not touch** — `ui/hub`, `ui/share`, `ui/viewer`. **Verification** — A, then L's second command with `--android` added.

## Slice 5 — Android screens, docs, version

| Path | Action | Symbols |
|---|---|---|
| `ui/hub/HubDevices.kt` | create | pure `hubGroups(machines, devices, paired, ownUser): List<HubGroup>`; `HubGroup(title, items)`, `HubItem(key, name, machine?, device?, own, computer, mismatch, removed)` |
| `ui/hub/DeviceCard.kt` | create | one card for every kind of device; replaces `MachineCard` and `TargetRow` in the hub |
| `ui/hub/HubScreen.kt`, `ui/hub/HubViewModel.kt`, `AppNav.kt`, `ui/share/ShareTargetDialog.kt`, `ui/nearby/NearbySection.kt`, `ui/nearby/SafeDialog.kt`, `ui/settings/SettingsSheet.kt`, `ui/viewer/ViewerActivity.kt` | edit | see below |
| `ui/account/AccountScreen.kt` | create | first start and changing; `ui/nearby/PairingDialog.kt` and `PasskeyDialog.kt` are deleted, `PairedDevices.kt` becomes `My devices` |
| `VERSION`, `linux/CMakeLists.txt`, `android/app/build.gradle.kts` | edit | `1.10.0`, `versionCode = 13` |
| `linux/CONTEXT.md`, `android/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`, `icm/docs/{features,history,roadmap-todos,nearby-sharing-draft}.md`, `icm/docs/site-coverage.json`, `site/index.html` | edit | contract, files, limits, features; the rule that pairing is for files only is replaced |

1. **One card.** `hubGroups` joins a saved computer with a device by `deviceId`, or else as `nearbyOf` does today, and then stores the link with `MachineRepository.link`. Order: `My devices` (paired, also absent ones as `Offline`), one group per other username, `Other devices`,
   `Saved computers` (not joined). Every id and every machine appears exactly once.
2. **Actions.** Tap on an own computer: `NearbyHub.connect`, then the viewer with `url` and `token`, without a dialog; when it is not nearby, its saved address as today. Tap on another person's computer: a sheet with `Send files` and `Ask to connect`; while waiting `Waiting for Karim to allow
   it…` with `Cancel`. Tap on any phone: choose files. The menu of a card has `Send files`, `Paste to clipboard` (own and saved computers), `Edit` and `Remove`, as far as they apply. For a joined, paired computer `Paste to clipboard` gets its token through `connect` too.
   The share dialog lists the same groups and sends to a joined computer through nearby sharing when it is reachable, else by upload.
3. **Viewer for strangers.** `ViewerActivity.createIntent` gets `trusted: Boolean`. When false, `autoSyncClipboard` is off, `readClipboard` answers empty, and nothing is stored in `machines.json`.
4. **First start.** `AccountScreen` comes before the hub while `setupDone` is false: username, passkey, repeat, `Save` and `Later`, with the texts of slice 3. Settings has `Username and passkey` with `Change` and `Remove`. Dialogs keep the protection of `SafeDialog.kt`.
   `NearbyRequestDialog` shows the texts of slice 2.
5. **Tests.** `hubGroups`: every combination of saved, nearby, paired, absent, Tailscale, two machines for one device; order and names. Screens: setup shown once, `Later`, request with username, waiting and cancel, an untrusted viewer without clipboard. Pictures of hub, setup and request in
   dark and light at 360 dp and with font scale 1.5, opened and checked.
6. **Docs.** Plain English for users in `site/index.html`, in `#next` until release. `features.md` entries `Nearby pairing` and `Nearby sharing` are rewritten and `Ask to connect` added; `site-coverage.json` matches. Exact values go only into `icm/_rules/11-stack-adapters.md`.

**Do not touch** — `web/`, `windows/`, signing. **Verification** — A, L with `--android`, I, and:

```bash
node --experimental-default-type=module --test tests/*.test.mjs
```

Pass when: `fail 0`.

## 04-verify

One fresh subagent runs every command above, reviews the diff for security (access from outside, tokens, attempt limits, prompts that can be faked, wiping) and does the Context Sync. A finding goes back as a small fix once the owner agrees. The run is archived as
`icm/_archive/runs/YYYY-MM-DD-one-account-one-list/`. What needs the Pixel 5 is listed there for the owner to try.

## Final gated step (irreversible — fresh explicit approval required)

- [ ] Commit, push, release 1.10.0 (tag, `site/` moved out of `#next`), watch CI, Release and Pages until green, update this computer and the Pixel 5

## Risks

- **Pairing now opens remote control.** A weak passkey costs more than in 1.9: hence 8 characters, one shared limit, keys instead of names, and the review in `04-verify`.
- **1.9 pairings end.** The owner sets the account once on each device; until then files need `Accept` again.
- **Mixed versions.** A 1.9 device cannot pair with 1.10. Files with Accept work both ways.
- **Tailscale** still lets the whole tailnet open this computer without asking (spec, Known limits).
- **Large slices.** Fewer runs mean more to redo when one fails. Slices 1 and 2, or 4 and 5, can still be split without changing the contract.
