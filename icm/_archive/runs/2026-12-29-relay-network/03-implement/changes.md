## Slice 1 — Version 3.3.0, credits in packages

- **UI:** Sibling: `settings/About.tsx` · Recipe: Settings · Components: `Card`, `Row`, `Icon` (`external`). No new token.
- **Files changed:** `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts`, `linux/packaging/deb/build-deb.sh`, `linux/packaging/deb/build-desktop-deb.sh`, `desktop/src/ui/settings/About.tsx`, `desktop/src/shared/api.ts`, `desktop/src/main/system.ts`, `desktop/src/ui/words/{de,en,es,fr,ja,ko,pt,zh-Hans,zh-Hant}.json`, `desktop/test/settings.test.tsx`, `site/index.html`
- **Tests added:** `desktop/test/settings.test.tsx` (`the About page names TailRemote and Lewis Orton`)
- **Deviations:** none
- **Verification:** `node --experimental-default-type=module --test tests/version.test.mjs tests/site.test.mjs` (4/4 pass), `(cd desktop && bun install --frozen-lockfile && bun run types && bun test)` (135/135 pass), `bash -n linux/packaging/deb/build-deb.sh && bash -n linux/packaging/deb/build-desktop-deb.sh` (exit 0), `python3 -I icm/_tools/check_caps.py` (0 violations; `site/index.html` 492 lines).

## Slice 2 — Contracts, one list of masters

- **Files changed:** `icm/docs/reach.md`, `relay/masters.json` (new), `linux/src/net/gd_masters_list.h` (new, generated), `.blocks/masters-header.py` (new), `.blocks/INDEX.md`, `tests/masters.test.mjs` (new)
- **Tests added:** `tests/masters.test.mjs` (header matches `relay/masters.json`; R16 validation checks)
- **Deviations:** none
- **Verification:** `python3 .blocks/masters-header.py --json relay/masters.json --out linux/src/net/gd_masters_list.h --check` (`{"masters": 0, "changed": false}`, exit 0), `node --experimental-default-type=module --test tests/masters.test.mjs` (2/2 pass), `python3 -I icm/_tools/links.py` (75 files, 109 links and inputs checked, 0 broken), `python3 -I icm/_tools/check_caps.py` (0 violations).

## Slice 3 — Relay: proven devices, owned entries, directory

- **Files changed:** `relay/Cargo.toml`, `relay/Dockerfile`, `relay/CONTEXT.md`, `relay/src/identity.rs` (new), `relay/src/masters.rs` (new), `relay/src/signal_msg.rs` (new), `relay/src/session.rs` (new), `relay/src/signal.rs`, `relay/src/registry.rs`, `relay/src/config.rs`, `relay/src/lib.rs`, `relay/src/main.rs`, `relay/tests/integration.rs`, `relay/tests/directory.rs` (new)
- **Tests added:** `relay/tests/directory.rs` (`proof_done_and_nonce_rules`, `parse_list_validates_version_scheme_and_cap`, `registry_private_ip_and_directory_ranking`, `ws_proof_ownership_32hex_and_secret_redaction`)
- **Deviations:** none
- **Verification:** `docker build --target test -f relay/Dockerfile relay` (exit 0; clippy `-D warnings` clean, all tests pass), `python3 -I icm/_tools/check_caps.py` (0 violations; `signal.rs` 122, `session.rs` 261, `registry.rs` 360 lines).

## Slice 4 — Relay: mode `edge`, port range, flows

- **Files changed:** `relay/src/ports.rs` (new), `relay/src/turn_auth.rs` (new), `relay/src/edge.rs` (new), `relay/src/config.rs`, `relay/src/turn.rs`, `relay/src/turn_handlers.rs`, `relay/src/main.rs`, `relay/src/lib.rs`, `relay/tests/edge.rs` (new), `relay/CONTEXT.md`
- **Tests added:** `relay/tests/edge.rs` (`edge_bad_start_exits_two`, `port_range_binds_within_bounds`, `edge_full_protocol_and_clean_exit`)
- **Deviations:** `run_turn_server` keeps its 5-arg signature as a wrapper around `run_turn_server_with_hooks` so unlisted `relay/tests/integration.rs` stays untouched; `edge.rs` reads stdin on a bounded OS thread because `tokio`'s `io-std` feature is not enabled in `relay/Cargo.toml`.
- **Verification:** `docker build --target test -f relay/Dockerfile relay` (exit 0; clippy `-D warnings` clean, `tests/edge.rs` 3/3 pass, `tests/integration.rs` 6/6 pass, `tests/directory.rs` pass), `python3 -I icm/_tools/check_caps.py` (0 violations; `turn_handlers.rs` 457, `edge.rs` 372, `turn.rs` 348, `config.rs` 318 lines).

## Slice 5 — Relay: challenges, eviction, tests for clients

- **Files changed:** `relay/src/probe.rs` (new), `relay/src/scores.rs` (new), `relay/src/challenge.rs` (new), `relay/src/checks.rs` (new), `relay/src/config.rs`, `relay/src/registry.rs`, `relay/src/signal_msg.rs`, `relay/src/signal.rs`, `relay/src/session.rs`, `relay/src/lib.rs`, `relay/src/main.rs`, `relay/tests/integration.rs`, `relay/tests/directory.rs`, `relay/tests/challenge.rs` (new), `relay/CONTEXT.md`
- **Tests added:** `relay/tests/challenge.rs` (`scoreboard_eviction_backoff_and_decay`, `scoreboard_five_of_ten_evicts_six_keeps`, `node_listed_after_one_pass_and_recall`, `foreign_stun_server_never_listed`, `wrong_cache_block_evicts_cache_keeps_turn`, `turn_credentials_work_and_eleventh_refused`, `selftest_validation_and_speed_limit`)
- **Deviations:** none (`relay/src/signal.rs` and `relay/tests/{integration,directory}.rs` are listed in the updated slice; `main.rs` switched to `into_make_service_with_connect_info` so peer IP reaches `Session` and `ChallengeHub` for address-keyed cache-only eviction)
- **Verification:** `docker build --target test -f relay/Dockerfile relay` (exit 0; clippy `-D warnings` clean, all tests pass), `python3 -I icm/_tools/check_caps.py` (0 violations; `probe.rs` 242, `scores.rs` 198, `challenge.rs` 350, `checks.rs` 227, `tests/challenge.rs` 334 lines).

## Slice 6 — Relay: sealed jobs through the master

- **Files changed:** none (stopped before editing)
- **Tests added:** none
- **Deviations:** `fail: deviation` — Step 2 changes `Session.tx` to `Outbox { tx: mpsc::UnboundedSender<String>, queued: Arc<AtomicUsize> }` and requires the writer task to lower `queued` after each frame, and every present `send_json` to go through it, but: (1) `relay/src/signal.rs` (unlisted) owns the WebSocket writer task (lines 87–93), `Session::new` call site (line 96), `PeerMap` (line 22), and `send_err(&tx, ...)` calls (lines 106, 114); (2) `relay/src/checks.rs` (unlisted) and `relay/src/challenge.rs` (on the Do-not-touch list) call `signal_msg::send_json`/`send_err` with `&mpsc::UnboundedSender<String>`; (3) `relay/src/registry.rs` (unlisted) has no public per-node getter for `score_cache`/`listed_cache` to pick the holder with the best score on `job_get`.
- **Verification:** not run (stopped on deviation before editing)

## Slice 6 — Relay: sealed jobs through the master

- **Files changed:** `relay/src/jobs.rs` (new), `relay/src/job_route.rs` (new), `relay/src/signal_msg.rs`, `relay/src/registry.rs`, `relay/src/lib.rs`, `relay/src/signal.rs`, `relay/src/session.rs`, `relay/tests/jobs.rs` (new), `relay/CONTEXT.md`
- **Tests added:** `relay/tests/jobs.rs` (`index_limits_holders_and_done_rules`, `ws_put_take_failover_done_and_holding`, `bad_part_and_outbox_room`)
- **Deviations:** none
- **Verification:** `docker build --target test -f relay/Dockerfile relay` (exit 0; clippy `-D warnings` clean, all tests pass), `python3 -I icm/_tools/check_caps.py` (0 violations; `jobs.rs` 307, `job_route.rs` 400, `session.rs` 363, `registry.rs` 450, `tests/jobs.rs` 424 lines).

## Slice 7 — Relay: caching server nodes, version 0.2.0

- **UI:** Sibling: existing tiles and table of `relay/src/admin_ui.html`. No new colour.
- **Files changed:** `relay/src/cache.rs` (new), `relay/src/cache_node.rs` (new), `relay/src/relay_client.rs`, `relay/src/main.rs`, `relay/src/config.rs`, `relay/src/admin.rs`, `relay/src/admin_ui.html`, `relay/src/lib.rs`, `relay/src/registry.rs`, `relay/Cargo.toml`, `relay/Dockerfile`, `relay/README.md`, `relay/CONTEXT.md`, `relay/tests/cache.rs` (new)
- **Tests added:** `relay/tests/cache.rs` (`cache_limits_and_expiry`, `cache_restart_cleans_damaged_and_keeps_valid`, `rejects_path_traversal_job_ids`, `cache_node_store_fetch_hash_drop_probe_and_challenge`, `mode_relay_against_master_in_one_process`)
- **Deviations:** `relay/src/lib.rs` exports `pub mod cache;` / `pub mod cache_node;` and adds `AppState.cache` (`set_cache`/`cache_stats`) so `/admin/api/stats` and integration tests can access the cache; `relay/src/registry.rs` adds `pub listed: bool` to `NodeInfo` so `/admin/api/nodes` includes `listed`.
- **Verification:** `docker build --target test -f relay/Dockerfile relay` (exit 0; clippy `-D warnings` clean, all tests pass), `docker build -t fayalrafa/lightsout-relay:0.2.0 -f relay/Dockerfile relay` (exit 0), `docker images fayalrafa/lightsout-relay:0.2.0 --format '{{.Size}}'` (`4.83MB`, under 8 MB), `python3 -I icm/_tools/check_caps.py` (0 violations; `admin_ui.html` 400, `CONTEXT.md` 40, `cache.rs` 397, `cache_node.rs` 366, `relay_client.rs` 363, `main.rs` 347, `registry.rs` 454 lines).

## Slice 8 — Relay program in the Linux packages

- **Files changed:** `scripts/build-relay-bin.sh` (new), `scripts/build-local-deb.sh`, `scripts/CONTEXT.md`, `linux/packaging/deb/build-deb.sh`, `.github/workflows/ci.yml`, `.github/workflows/release.yml`
- **Tests added:** none (`ci.yml` adds `dpkg-deb -c` check for `/lightsout-relay$` in both packages)
- **Deviations:** `scripts/build-relay-bin.sh` accepts `static-pie linked` in addition to `statically linked` because `file` reports `static-pie linked` on the musl Rust binary from `relay/Dockerfile`.
- **Verification:** rebuilt `linux/build-headless` with `-DGHOSTDESK_VERSION=3.3.0 -DGHOSTDESK_ENABLE_HUB_UI=OFF`; `bash -n` on all 3 scripts (exit 0); `bash scripts/build-relay-bin.sh --out dist/relay` (`dist/relay/lightsout-relay`, exit 0); `bash linux/packaging/deb/build-deb.sh --binary linux/build-headless/ghostdesk-cli --version 3.3.0 --variant headless --relay-bin dist/relay/lightsout-relay --out-dir dist` (exit 0, `copyright` includes `usr/lib/ghostdesk-headless/lightsout-relay` paragraph); `dpkg-deb -c dist/ghostdesk-headless_3.3.0_amd64.deb | grep -c 'usr/lib/ghostdesk-headless/lightsout-relay$'` → `1`; `python3 -I icm/_tools/check_caps.py` (0 violations).

## Slice 9 — Shared: distance probes and ranking

- **Files changed:** `shared/reach/lo_reach.h`, `shared/reach/lo_rank.c` (new), `shared/CMakeLists.txt`, `linux/tests/test_reach_rank.c` (new), `linux/CMakeLists.txt`, `shared/CONTEXT.md`
- **Tests added:** `linux/tests/test_reach_rank.c` (`test_request_and_answers`, `test_number_and_over`, `test_sort_and_medians`)
- **Deviations:** none
- **Verification:** `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full` (exit 0), `ctest --test-dir linux/build-full --output-on-failure -R '^test_reach_(rank|find|dht|stream|nostr)$'` (5/5 pass), `python3 -I icm/_tools/check_caps.py` (0 violations; `lo_rank.c` 148, `lo_reach.h` 341 lines).

## Slice 10 — Linux: list of masters, three tiers

- **Files changed:** `linux/src/net/gd_masters.h` (new), `linux/src/net/gd_masters.c` (new), `linux/src/net/gd_masters_get.c` (new), `linux/src/util/tr_curl.h`, `linux/CMakeLists.txt`, `linux/tests/test_masters.c` (new)
- **Tests added:** `linux/tests/test_masters.c` (`test_parse_valid_and_invalid`, `test_caps_and_dedup`, `test_load_and_keep`, `test_get_refuses_http`)
- **Deviations:** none
- **Verification:** `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full` (exit 0), `ctest --test-dir linux/build-full --output-on-failure -R '^test_masters$'` (1/1 pass), `python3 -I icm/_tools/check_caps.py` (0 violations; `gd_masters.h` 30, `gd_masters.c` 154, `gd_masters_get.c` 118, `test_masters.c` 194 lines).

## Slice 11 — Linux: directory client, state, CLI

- Files changed: `linux/src/net/gd_dir.h` (new), `linux/src/net/gd_dir.c` (new), `linux/src/net/gd_dir_list.c` (new), `linux/src/net/gd_dir_page.c` (new), `linux/src/net/gd_net.h`, `linux/src/net/gd_net_page.c`, `linux/src/net/gd_net.c`, `linux/src/cli_net.c`, `linux/CMakeLists.txt`, `linux/tests/test_dir.c` (new), `linux/tests/test_net.c`, `linux/CONTEXT.md`
- Tests added: `linux/tests/test_dir.c` (`prove` signs list id despite foreign `nonce`, `directory` filtering/cap/own-id skip, RTT sort from fed `probe_ok`, state JSON shape, listener dispatch, failover to second master); `linux/tests/test_net.c` (no connection to listening master from `GHOSTDESK_TEST_MASTERS` while off or without an account)
- Deviations: edited `linux/src/net/gd_net.c` (2 lines: `#include "gd_dir.h"` and `gd_dir_network_changed(net->dir)` in `addresses()`) as directed by edit instruction 2, though omitted from the summary table.

## Slice 12 — Linux: 48 hours, 5 MiB, three nodes

- **Files changed:** `linux/src/services/gd_node.h`, `linux/src/services/gd_node_internal.h`, `linux/src/services/gd_node.c`, `linux/src/services/gd_node_store.c`, `linux/src/services/gd_node_take.c`, `linux/src/services/gd_node_peers.c`, `linux/src/services/gd_chat_mail.c`, `linux/tests/test_node.c`
- **Tests added:** `linux/tests/test_node.c` (`test_passing_on` with fourth node D receiving none; `test_raw` raw `get` from a `node:true` peer answered with nothing; `test_store` 5 MiB own giver quota + 1 byte `GD_NODE_LIMIT` and 7-day `till` clamped to 48 h on load)
- **Deviations:** edited `linux/src/services/gd_node_internal.h` (removed `node_link_t.want`, `want_count`, `want_cap`) as directed by edit instruction 4, though omitted from the summary line. `gd_node_tick.c`'s `needed()` already returned true for a give when `n->on` (no edit required). `linux/tests/test_mail.c` passed as is (no edit required).
- **Verification:** `cmake --build linux/build-full && ctest --test-dir linux/build-full --output-on-failure -R '^test_(node|mail|chat|sync|reach)$'` (5/5 pass), `python3 -I icm/_tools/check_caps.py` (1515 files checked, 0 violations, 135 exceptions).

## Slice 13 — Linux: messages through a master

- **Files changed:** none (stopped before editing)
- **Tests added:** none
- **Deviations:** `fail: deviation` — `linux/src/net/gd_dir.h` and `linux/src/net/gd_dir.c` are not listed in Slice 13, but `gd_dir_jobs.c` cannot safely implement the spec without them: (1) `d->ws` is owned exclusively by the directory thread (`dir_main`, no mutex), so `gd_net_ws_room(d->ws)` can only be polled and `job_part` frames flushed on `dir_main` via a `gd_dir_jobs_tick(d, now_ms)` hook in `tick_ready()`; otherwise a job larger than the 512 KiB WS out buffer (~9 of 37 parts for 1.2 MiB) stalls once `job_go` returns with no further server message, and a separate thread touching `d->ws` would be a data race / UAF on `drop_conn()`. (2) `gd_dir_listen` only receives unhandled server messages and provides no callbacks for `drop_conn()`, `!gd_net_on()` (switch off during a give), or reconnect (needed to enforce 10 s `job_go` / 60 s `job_kept` timeouts and retry failed takes up to 3 connections). (3) `struct gd_dir` has no `jobs` field and `gd_dir_free()` has no cleanup hook, which would leak or cause ABA collisions across sequential `gd_dir_t` instances in a global table. (4) Also note `net/` may not include `services/gd_node.h` for `GD_NODE_DATA_MAX`, so `gd_dir_jobs.c` should define `1200000u` from R19; `gd_dir_jobs.c` will also need to be added to `test_net`, `test_dir`, `test_masters` alongside `TR_LINUX_SOURCES` and `test_dir_jobs` if `gd_dir.c` calls it directly.
- **Verification:** not run (stopped on deviation before editing)

## Slice 13 — Linux: messages through a master

- **Files changed:** `linux/src/net/gd_dir_jobs.h` (new), `linux/src/net/gd_dir_jobs.c` (new), `linux/src/net/gd_dir.h`, `linux/src/net/gd_dir.c`, `linux/src/net/gd_net.h`, `linux/src/net/gd_net_ws.c`, `linux/src/services/gd_chat_mail_internal.h` (new), `linux/src/services/gd_chat_mail_in.c` (new), `linux/src/services/gd_chat_mail.c`, `linux/CMakeLists.txt`, `linux/tests/test_dir_jobs.c` (new), `linux/tests/test_mail.c`, `linux/CONTEXT.md`
- **Tests added:** `linux/tests/test_dir_jobs.c` (100 000-byte give in 4 parts checked by SHA-256, 3 nodes excluding own id, wrong `n`, job longer than declared `size`, valid take sending `job_done`, switch off mid-give); `linux/tests/test_mail.c` (`test_master_kept_still_nostr`: message kept by a master is still offered to `gd_net_mail`, and only once)
- **Deviations:** none (`gd_dir_jobs.c` defines `DATA_MAX` as `1200000u` from R19 instead of including `services/gd_node.h` to respect the `net/` layer boundary; `src/net/gd_dir_jobs.c` added to `TR_LINUX_SOURCES`, `test_net`, `test_dir`, `test_masters`, and `test_dir_jobs`)
- **Verification:** `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full` (exit 0), `ctest --test-dir linux/build-full --output-on-failure -R '^test_(dir|dir_jobs|mail|chat|net|node)$'` (6/6 pass), `python3 -I icm/_tools/check_caps.py` (1520 files checked, 0 violations; `gd_dir_jobs.c` 397, `gd_chat_mail.c` 312, `gd_net_ws.c` 414 lines).

## Slice 14 — Linux: edge child and self-test

- **Files changed:** none (stopped before editing)
- **Tests added:** none
- **Deviations:** `fail: deviation` — `linux/src/net/gd_dir.h` and `linux/src/net/gd_dir.c` are not listed in Slice 14, but `gd_dir_check.c` cannot correctly implement `ping` and `speed` (R17/R18) without them: (1) `gd_dir.c:147` swallows `{"type":"pong"}` (`else if (strcmp(type, "pong") == 0) { /* heard_ms already updated */ }`) and never dispatches `pong` to `gd_dir_listen()` callbacks, so `gd_dir_check.c` cannot receive `pong` replies or measure the 10-ping RTTs required by R18 `master`; (2) `gd_net_ws.c` bounds outbound buffering at `OUT_CAP = 512 KiB` and `gd_dir.h` has `GD_DIR_OUTQ = 32` with no public room check, while R17 `speed` sends 32 × `speed_part` (32 768 bytes raw → ~43.7 KiB base64 JSON each, ~1.4 MiB total). Safe pacing requires polling `gd_net_ws_room(d->ws)` on `dir_main` via a `gd_dir_check` hook/tick in `gd_dir.{h,c}` (plus a `gd_dir_check` field/reset/free if driven on `dir_main`), matching Slice 13's `gd_dir_jobs` pattern; calling `gd_dir_send()` 32 times overflows `OUT_CAP` and drops parts, and reading `d->ws` from another thread is a data race / UAF on `drop_conn()`. (3) `gd_dir.h` also has no public getter for whether any masters are known (`masters.count > 0`) for `gd_node_check_tier(..., masters_known, ...)` (though `gd_dir_state()` JSON could be parsed as a workaround), and `src/net/gd_dir_check.c` will need to be added to `TR_LINUX_SOURCES` plus `test_net`, `test_dir`, `test_dir_jobs`, `test_masters` if `gd_dir.c` calls into it directly. (Note: `gd_dir.c` is currently 421 lines.)
- **Verification:** not run (stopped on deviation before editing)

## Slice 14 — Linux: edge child and self-test

- **Files changed:** `linux/src/util/gd_edge.h` (new), `linux/src/util/gd_edge.c` (new), `linux/src/net/gd_dir_check.h` (new), `linux/src/net/gd_dir_check.c` (new), `linux/src/net/gd_dir.h`, `linux/src/net/gd_dir.c`, `linux/src/services/gd_node_check.h` (new), `linux/src/services/gd_node_check.c` (new), `linux/src/services/gd_node_measure.c` (new), `linux/src/services/gd_node_internal.h`, `linux/CMakeLists.txt`, `linux/tests/fake-edge.py` (new), `linux/tests/test_edge.c` (new), `linux/tests/test_node_check.c` (new), `linux/CONTEXT.md`
- **Tests added:** `linux/tests/fake-edge.py` (R18 MODE=edge protocol fake), `linux/tests/test_edge.c` (start/ready/seen/opened/stats, no secret in `/proc/<pid>/{environ,cmdline}`, hang killed in <3 s via process-group SIGKILL, child death emits `ended`, missing `GHOSTDESK_RELAY_BIN` returns NULL), `linux/tests/test_node_check.c` (12-case tier table, atomic 0600 `check.json` save/load, damaged JSON and wrong schema rejected, local `disk`/`memory` probes removing `check.tmp`)
- **Deviations:** none (process group `setpgid(0, 0)` + `kill(-e->pid, SIGKILL)` added in `gd_edge.c` so hanging children that spawn sub-processes close stdout and reap cleanly within 3 s; `gd_dir_check.c` 345 lines, `gd_node_check.c` 344 lines)
- **Verification:** `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full` (exit 0), `ctest --test-dir linux/build-full --output-on-failure -R '^test_(edge|node_check|dir|proc)$'` (4/4 pass), `python3 -I icm/_tools/check_caps.py` (1530 files checked, 0 violations, 135 exceptions).

## Slice 15 — Linux: chores behind the test

- **Files changed:** `linux/src/services/gd_node_wan.c` (new), `linux/src/services/gd_node_internal.h`, `linux/src/services/gd_node.c`, `linux/src/services/gd_node_page.c`, `linux/src/services/gd_node_tick.c`, `linux/src/cli_node.c`, `linux/tests/test_node.c`, `linux/tests/test_node_wan.c` (new), `linux/tests/test_mail.c`, `linux/CMakeLists.txt`, `linux/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`
- **Tests added:** `linux/tests/test_node_wan.c` (409 gate without check, all 7 failed-item reasons for cache and relay, unfit auto-off + log on failing re-check, `chores`/`check`/`listed` state fields, manual check rate-limit 429, `probe` → `probe_ok`, `fetch` unknown → `gone:true`, 5 MiB + 1 byte `store` → `store_no` `limit`, malformed messages ignored, `registered` → `holding`, cache challenge store/recall SHA-256, `evicted` clears `listed`)
- **Deviations:** none (`gd_node_wan.c` 416 lines, `gd_node.c` 338 lines, `cli_node.c` 156 lines; `gd_node.h` and `gd_node_log.c` required no change since `gd_node_set` is internal in `gd_node_internal.h` and `gd_node_log` already formats `ev`/`why`)
- **Verification:** `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full` (exit 0), `ctest --test-dir linux/build-full --output-on-failure -R '^test_(node|node_wan|node_check|mail|host_hub)$'` (5/5 pass), `python3 -I icm/_tools/check_caps.py` (1532 files checked, 0 violations, 135 exceptions).

## Slice 16 — Linux: traffic list, relays for calls

- **Files changed:** none (stopped before editing)
- **Tests added:** none
- **Deviations:** `fail: deviation` — `linux/src/nearby/tr_reach_stream.c` is not listed in Slice 16's files, but Slice 16 requires `tr_reach_passing(tr_nearby_t *, tr_reach_pass_t *out, size_t cap)` with `bytes` counted "where a passed chunk leaves". In the codebase, passed stream chunks leave only in `turn_passed()` (`linux/src/nearby/tr_reach_stream.c:218`, `(void)send_data(l, st->s, frame, len);`) and passed datagrams leave in `tr_reach_data()` (`linux/src/nearby/tr_reach_stream.c:298`, `(void)tr_nearby_channel_send(st->other->ch, REACH_DGRAM, copy, len, true);`). `reach_stream_t.taken` is reset on every `ok` acknowledgement so there is no cumulative byte counter, and `tr_reach_pass.c` only calls `tr_reach_tokens_locked(l, want)` for `st->limited` (stranger) streams without stream or destination context. Counting passed bytes requires adding `uint64_t passed_bytes` to `reach_stream_t` (`tr_reach.h`, listed) and incrementing it in `tr_reach_stream.c` (unlisted; currently 478 lines). Minor note: `gd_dir_source()` is not stubbed in `test_node_wan.c`/`test_mail.c`, so `gd_node_wan.c` should use `#pragma weak gd_dir_source` (or those two test files should be listed for stubs). `gd_dir_turn.c` can use the public `gd_dir_listen`/`gd_dir_send`/`gd_dir_relays`/`gd_dir_status` APIs without editing `gd_dir.{h,c}` (leaving 1 of 4 listener slots free when both `gd_node_wan` and `gd_dir_turn` are attached).
- **Verification:** not run (stopped on deviation before editing)

## Slice 16 — Linux: traffic list, relays for calls

- **Files created:** `linux/src/services/gd_node_traffic.c` (296 lines), `linux/src/net/gd_dir_turn.h` (27 lines), `linux/src/net/gd_dir_turn.c` (172 lines).
- **Files edited:** `linux/src/services/gd_node_internal.h`, `linux/src/services/gd_node_page.c`, `linux/src/services/gd_node_take.c`, `linux/src/services/gd_node_peers.c`, `linux/src/services/gd_node_wan.c`, `linux/src/nearby/tr_reach.h`, `linux/src/nearby/tr_reach_stream.c` (480 lines), `linux/src/nearby/tr_reach_pass.c`, `linux/src/net/gd_dir.h`, `linux/src/net/gd_dir.c`, `linux/src/services/gd_call_page.c` (417 lines), `linux/src/cli_node.c` (177 lines), `linux/CMakeLists.txt`, `linux/CONTEXT.md`, `icm/_rules/11-stack-adapters.md`, `icm/_rules/05-security-and-secrets.md`.
- **Tests added/updated:** `linux/tests/test_node.c` (kept/refused/delivered job rows, known/unknown TURN flow codes, no relay IPs in `node.log` or hub state), `linux/tests/test_dir.c` (unsolicited TURN credentials ignored, loopback STUN-ranked relay requests and stores TURN credentials), `linux/tests/test_call.c` (`ice` list with net off, STUN only, and STUN + TURN credentials).
- **Deviations:** none (after master-plan update included `tr_reach_stream.c`).
- **Verification:** `cmake --build linux/build-full` clean, `ctest -R '^test_(node|node_wan|dir|call|reach)$'` 5/5 pass, `check_caps.py` 0 violations.

## Slice 17 — Isolated network test `relay-e2e`

- **Files changed:** none (stopped before editing)
- **Tests added:** none
- **Deviations:** `fail: deviation` — `relay/src/registry.rs:434-439` (`is_public_ipv4`) rejects RFC 5737 documentation/TEST-NET-3 addresses (`203.0.113.0/24`) via `ip.is_documentation()`, and `relay/src/config.rs:139` hardcodes `allow_private_nodes: false` in `Config::from_env()` with no env var to allow test-network endpoints (`allow_private_nodes: true` exists only in `test_default()`). Both `registry::validate_endpoint` (`relay/src/registry.rs:450`) and `checks::selftest` (`relay/src/checks.rs:78`) reject `203.0.113.x` with `"private address"` / `"invalid"`. Slice 17 requires reusing `World` from `net-e2e.py` (Do not touch), whose entire outer network is `203.0.113.0/24` (`FAKES=203.0.113.10`, `World.public()` hardcoded to `203.0.113.50/24`, masters specified as `203.0.113.20` and `203.0.113.21`), so `MODE=relay` registration, `MODE=all` self-registration (`relay/src/main.rs:119-135`), and `selftest` for `carol` fail on the unmodified `lightsout-relay` binary (blocks `directory`, `cache`, `limits`, `check`, `relay`, `evict`).
- **Verification:** not run (stopped on deviation before editing)

## Slice 17 — Isolated network test `relay-e2e`

- **Files changed:** `relay/src/config.rs`, `relay/README.md`, `.blocks/tls-front.py` (new, 101 lines), `.blocks/relay-e2e.py` (new, 397 lines), `.blocks/INDEX.md`, `icm/_rules/11-stack-adapters.md`
- **Tests added:** `.blocks/relay-e2e.py` (8 stories: `directory`, `failover`, `cache`, `limits`, `check`, `relay`, `evict`, `off`) and loopback TLS round-trip smoke test of `.blocks/tls-front.py`
- **Deviations:** none (namespace stories skipped with exit `77` on this host because unprivileged user namespaces are blocked: `unshare: write failed /proc/self/uid_map: Operation not permitted`)
- **Verification:** `cmake --build linux/build-hooks` (exit 0, 812/812), `docker build --target test -f relay/Dockerfile relay` (exit 0), `bash scripts/build-relay-bin.sh --out dist/relay` (exit 0, 2.94 MB), `python3 -m py_compile .blocks/tls-front.py .blocks/relay-e2e.py` (exit 0), loopback TLS smoke test (`{"ok": true, "tls_echo": "echo:hello-tls", "exit": 0}`), `relay-e2e.py` exit `77`, `net-e2e.py` exit `77`, `check_caps.py` (0 violations), `links.py` (0 broken).

## Slice 18 — Desktop: relays, chores and the check

- **UI:** Sibling: `settings/Node.tsx` · Recipe: Settings · Components: `Card`, `Row`, `SwitchRow`, `Button`, `Icon` (`check`, `node`), `.progress`, `.secret`
- **Files changed:** `desktop/src/shared/state.ts`, `desktop/src/shared/api.ts`, `desktop/src/main/calls.ts`, `desktop/src/ui/settings/Directory.tsx` (new, 58 lines), `desktop/src/ui/settings/NodeCheck.tsx` (new, 41 lines), `desktop/src/ui/settings/Internet.tsx` (70 lines), `desktop/src/ui/settings/Node.tsx` (114 lines), `desktop/src/ui/settings/NodeLog.tsx` (66 lines), `desktop/src/ui/words/{de,en,es,fr,ja,ko,pt,zh-Hans,zh-Hant}.json`, `desktop/test/settings.test.tsx`, `desktop/test/sample-state.json`, `desktop/CONTEXT.md`
- **Tests added:** `desktop/test/settings.test.tsx` (`nodeSet` with `relay`, `nodeCheck`, `unfit` log line, old host without new fields, chores/check/failed reason/running/not-checked states, directory with nodes and with no master)
- **Deviations:** none
- **Screenshots:** `dist/shots-relay/{privacy,internet-dir,internet-nomaster,node-check,node-running,node-none}-{1180x760,420x640}.png` (12 PNGs inspected beside `Settings › Privacy`; zero errors, zero overflow, zero small targets)
- **Verification:** `bun run types && bun test && bun run build` (exit 0), `desktop-shots.py` (exit 0, 12 shots), `check_ui.py` (`{"ok": true, "count": 0, "findings": []}`), `check_caps.py` (0 violations).

## Slice 19 — Desktop: traffic

- **UI:** Sibling: `settings/NodeLog.tsx` · Recipe: Settings, with a Sheet for all · Components: `Card`, `Row`, `Button`, `Sheet`
- **Files changed:** `desktop/src/shared/state.ts`, `desktop/src/shared/api.ts`, `desktop/src/main/calls.ts`, `desktop/src/ui/settings/Traffic.tsx` (new, 135 lines), `desktop/src/ui/settings/Node.tsx`, `desktop/src/ui/words/{de,en,es,fr,ja,ko,pt,zh-Hans,zh-Hant}.json`, `desktop/test/settings.test.tsx`, `desktop/CONTEXT.md`
- **Tests added:** `desktop/test/settings.test.tsx` (`nodeTraffic` call and `shownAnswer`, `trafficWords` for all kinds/ways/statuses and unknown fallback, empty state, 9 rows showing 8 + `Show all`, ended row `dim`, `master` link selectable, hidden when both chores off)
- **Deviations:** none
- **Screenshots:** `dist/shots-traffic/{traffic-empty,traffic-one,traffic-many,traffic-sheet,traffic-log}-{1180x760,420x640}.png` (10 PNGs inspected beside `Log`; zero errors, zero overflow, zero small targets)
- **Verification:** `bun run types && bun test && bun run build` (exit 0), `desktop-shots.py` (exit 0, 10 shots), `check_caps.py` (0 violations).

## Slice 20 — Site, catalog, rules, full checks

- **Files changed:** `site/index.html` (493 lines), `site/features.html`, `icm/docs/features.md`, `icm/docs/features/devices.md`, `icm/docs/site-coverage.json`, `icm/docs/history.md`, `README.md`, `AGENTS.md` (59 lines), `CONTEXT.md`
- **Tests added:** none
- **Deviations:** none (entry-point CLI list in `icm/docs/features.md` writes `ghostdesk node relay`, `ghostdesk node check`, `ghostdesk node traffic` without bare `|` so `tests/site.test.mjs`'s `split('|')` table parser reads 7 cells; `unshare -rn ... test_mdns` is blocked on this host with `unshare: write failed /proc/self/uid_map: Operation not permitted`, same as Slice 17)
- **Verification:** `node --experimental-default-type=module --test tests/*.test.mjs` (176/176 pass), `ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'` (91/91 pass, 83.29 s), `python3 tests/web_smoke.py` (PASS, 17.82 s, 0 errors), `(cd desktop && bun run types && bun test && bun run build)` (138/138 pass, exit 0), `docker build --target test -f relay/Dockerfile relay` (exit 0), `python3 -I icm/_tools/links.py` (75 files, 110 links/inputs, 0 broken), `python3 -I icm/_tools/check_caps.py` (1538 files, 0 violations, 135 exceptions), `python3 -I icm/_tools/check_icm.py` (18 archived runs, 0 violations), `check_ui.py` (`ok: true`, 0 findings).

## After the review — faults found by running the isolated network tests

- **Relay:** the master passes `probe` on (`distance.rs`, R16; it was missing, so no caching node was ever used); a public master gives credentials for its own relay, and its own cache no longer fills its queue for good after 4 MiB (`self_node.rs`, moved out of `main.rs`).
- **Host:** a second check keeps to the master's limits and asks the relay that runs already (`gd_dir_check.c`, `gd_node_check.c`); a fetched job goes out in parts as there is room (`gd_node_fetch.c`), where one above about 370 KB was cut off; the earlier master is taken back in test builds too, and the search starts from the top after a steady connection; relays without `turn` are not asked for credentials.
- **Tests:** `relay-e2e.py` had a certificate that rustls refuses, asked the master from the wrong namespace and used a reserved word of `nft`: it could not pass. It runs its stories side by side now, with three new ones: `recheck`, `own`, `large`. New: `relay/tests/own_node.rs`, cases in `test_node_wan.c` and `test_dir_jobs.c`. CI runs `net-e2e` and `relay-e2e`.
