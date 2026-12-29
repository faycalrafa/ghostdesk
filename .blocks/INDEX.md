BLOCKS. Scripts in this repo are reusable blocks in .blocks/. Rules:
1. Check the block index below first. If a block fits, run it. If one almost fits, add a param to it.
2. A script you would run twice, or over ~10 lines, becomes a block, not a heredoc or a /tmp file.
3. Inputs are params. No hardcoded paths, ids, ports or dates.
4. Print one small JSON object: the answer, not the data. Filter, count and truncate in code.
5. Exit 0 on success, non-zero with {"error": ...} on failure.
6. Safe to re-run: idempotent, no prompts, cleans up after itself.
7. Header first: name, summary, params, effects, example. caveman-blocks lint checks it.
8. Compose: call existing blocks with caveman-blocks run instead of copying their code.

Index:
- web-shots: screenshot viewer screens with mock data; report overflow and small touch targets. `python3 .blocks/web-shots.py --out <dir> --sizes 412x915 --states menu,control`
- live-fps: run a built host on a test port and measure its encoded fps per quality, still and moving screen. `python3 .blocks/live-fps.py --bin linux/build-full/ghostdesk`
- nearby-e2e: run two built hosts in an isolated network and check nearby sharing end to end; `--chat` runs the chat story over three hosts; `--android` checks the Android code against one host. `python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli [--chat|--android]`
- reach-e2e: run built hosts in isolated networks (two interfaces, no multicast, behind a second router, default route elsewhere) and check that they find and reach each other; needs a `-DGHOSTDESK_TEST_HOOKS=ON` build, or `--fake-sysfs` for another one. `python3 .blocks/reach-e2e.py --bin linux/build-hooks/ghostdesk-cli`
- net-e2e: run built hosts behind two home routers with `net-fakes.py` as their Internet and check being reached over it (search, friend request, chat, file, relay-only, through a node, switch off sends nothing); needs a `-DGHOSTDESK_TEST_HOOKS=ON` build. `--android` checks the Android code against one host (needs JAVA_HOME). `python3 .blocks/net-e2e.py --bin linux/build-hooks/ghostdesk-cli`
- fetch-e2e: chat downloads between two built hosts on slowed links: speed, restarts, delay of messages; needs a `-DGHOSTDESK_TEST_HOOKS=ON` build. `python3 .blocks/fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli`
- pairing-vectors: recompute the passkey and account test vectors without the C or Kotlin code, check the RFC 5054 group, compare with the fixture; `--write` replaces it. `python3 .blocks/pairing-vectors.py`
- reach-vectors: recompute the find-key vectors (R6) without the C code and compare with the fixture; `--write` replaces it. `python3 .blocks/reach-vectors.py`
- panel-shots: render the Linux panel's list and sheets to PNGs without a window. `python3 .blocks/panel-shots.py --build linux/build-full --out <dir>`
- android-shots: run the screen tests on a throwaway emulator and take hub, setup and request pictures; never touches a phone; `--steps` also walks through the app with phone-shots. Build the debug and androidTest apks first. `python3 .blocks/android-shots.py --out <dir>`
- i18n-add: add viewer strings or the desktop app's `desk.*` words (English and the eight packs) from one JSON file and set I18N_VERSION. `python3 .blocks/i18n-add.py --data strings.json --after hub.chat.unread`
- hub-shots: open the local hub page over a mock API in headless Chrome; report errors, overflow, small remote buttons and posts; `--page` opens another page of `web/`, such as the controller. `python3 .blocks/hub-shots.py --out <dir> --state state.json --steps steps.json`
- ble-echo: bind an AF_BLUETOOTH/BTPROTO_L2CAP SOCK_STREAM server socket and relay bytes to 127.0.0.1:<target-port>. `python3 .blocks/ble-echo.py --psm 0 --target-port <port>`
- phone-shots: walk through the app on a connected, unlocked phone and save a picture of each step; report small touch targets and controls beyond the screen. Never types, installs or stops the app. `python3 .blocks/phone-shots.py --serial <id> --steps steps.json --out <dir>`
- desktop-start: start the built desktop app in Electron against a fake host, off screen; check that the page has no Node, network or key. `python3 .blocks/desktop-start.py --out <file.png> [--state state.json] [--down] [--close] [--packaged --electron <dir>/usr/bin/ghostdesk-desktop]`
- desktop-shots: open the desktop app's built page with a fake bridge in headless Chrome; pictures, errors, overflow, small targets, scrolling pages and the calls made. `python3 .blocks/desktop-shots.py --out <dir> [--steps steps.json] [--sizes 1180x760,420x640] [--lang fr]`
- desktop-deb: check a built `ghostdesk-desktop` package and run its install, upgrade and removal in a temporary root, without root rights. `python3 .blocks/desktop-deb.py --deb dist/ghostdesk-desktop_<ver>_amd64.deb [--extract <dir>]`
- person-vectors: verify the person card test vectors with `openssl`; `--write` signs them anew from two fixed test secrets. `python3 .blocks/person-vectors.py`
- `icon-render`: render an SVG icon to square transparent PNGs; at 32 px and below it drops the halo and scales the drawing by `--small-scale`. `python3 .blocks/icon-render.py --svg web/icon.svg --out dist/icons --sizes 512,180,32`
- `svg-vector`: write an SVG icon's drawing into an Android drawable, between its `logo` marks. `python3 .blocks/svg-vector.py --svg web/icon.svg --into <drawable.xml> --place 25.2,25.2,0.6`
- mail-vectors: check the sealed-job test vectors (R7) with Python's `cryptography`, without the C or Kotlin code; `--write` makes them anew. `python3 .blocks/mail-vectors.py`
- relay-check: check the real Nostr relays with throw-away keys and random content (kind 20445 live, 4455 of 45 KiB stored); network; `--write-fixture` makes the event vectors with plain Python BIP-340. `python3 .blocks/relay-check.py`
- dht-check: put and read back one random record on the real DHT with the C code; network. `python3 .blocks/dht-check.py --bin linux/build-full/test_reach_dht`
- net-fakes: a DHT of 20 nodes, STUN and two Nostr relays on one address for tests; prints their ports and serves until stdin closes. `python3 .blocks/net-fakes.py --loss 5 --symmetric`
- masters-header: validate `relay/masters.json` by R16 and write `GD_MASTERS_BUILTIN` in `linux/src/net/gd_masters_list.h`; `--check` compares without writing. `python3 .blocks/masters-header.py --json relay/masters.json --out linux/src/net/gd_masters_list.h --check`
- tls-front: accept TLS on `--listen` and forward raw bytes to `--to` until stdin closes; stands for Caddy in isolated tests. `python3 .blocks/tls-front.py --listen 127.0.0.1:8443 --to 127.0.0.1:8080 --cert cert.pem --key key.pem`
- relay-e2e: run built hosts and `lightsout-relay` masters/nodes in isolated namespaces with `tc netem` delays and check the directory, failover, cache, limits, check, recheck, own (a master's own relay), large (a job of 900 KiB), relay, evict and off stories, four at once (`--jobs`); needs `-DGHOSTDESK_TEST_HOOKS=ON`. `python3 .blocks/relay-e2e.py --bin linux/build-hooks/ghostdesk-cli --relay dist/relay/lightsout-relay`
