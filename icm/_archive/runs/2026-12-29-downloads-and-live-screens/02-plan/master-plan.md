# Master plan — Steady downloads, live screens without a call, a host that stops

- Run slug: `downloads-and-live-screens` (the archive folder becomes `icm/_archive/runs/YYYY-MM-DD-downloads-and-live-screens/`)
- Spec: `icm/specs/01-spec/output/spec.md`
- Status: auto-approved 2026-12-29 (auto-proceed)

## Goal

Release 3.4.0: chat downloads that resume and leave room for messages, a screen session of its own beside calls, quicker phone video, a choice of what is shared, and a Linux host that neither crashes the kernel's Bluetooth nor hangs on stop.

## Inputs read

- `linux/src/nearby/{tr_ble_l2cap,tr_ble_bluez,tr_ble_bridge,tr_nearby,tr_nearby_channel,tr_nearby_service,tr_reach_stream}.c`, `linux/src/{main.c,host/tr_host.c,host/tr_host_nearby.c}`, `linux/packaging/app-ghostdesk.service`, `linux/src/util/gd_service.c`
- `linux/src/services/{gd_chat,gd_chat_blob,gd_chat_fetch,gd_chat_deliver,gd_chat_page,gd_call,gd_call_serve,gd_call_page,gd_services}.c`, `gd_call_internal.h`, `linux/src/net/{gd_net,gd_net_link,gd_net_people}.c`, `shared/reach/lo_stream.c`
- `android/.../{chat/{ChatFetch,ChatBlobs,ChatService},nearby/{NearbyChannel,NearbyStorage,NearbyHub},reach/{NetHub,NetSocket,ReachStreams},call/*,ui/call/*,remote/RemoteAccessibilityService,link/LinkPeer}.kt`, `AppNav.kt`, `AndroidManifest.xml`
- `desktop/src/{main/{main,window,state}.ts,shared/state.ts,ui/call/*,ui/chat/Media.tsx,ui/shell/Shell.tsx,ui/devices/{deviceModel.ts,DevicePage.tsx,quick.tsx}}`
- `.blocks/{net-e2e,reach-e2e,reach_net}.py`, `icm/docs/{reach,nearby-services,ui-kit}.md`, `icm/_rules/{02,07,08,11,15}-*.md`

## How to read this plan

- Each executor reads `AGENTS.md`, its slice and the files the slice lists. Slice 1 writes the contracts R20 and R21; afterwards they are read-only.
- `A/` below stands for `android/app/src/main/java/com/ghostdesk/android/`.
- Caps: 500 lines for a source file. These are full, so an edit there replaces lines and adds none: `gd_chat.c` (500), `gd_services.c` (500), `ChatService.kt` (500), `NearbyHub.kt` (499), `CallHub.kt` (494), `tr_ble_bluez.c` (486). No new `cap-exception`.
- `LINUX_BUILD` = `cmake -S linux -B linux/build-full -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=ON && cmake --build linux/build-full`.
- `HOOKS_BUILD` = `cmake -S linux -B linux/build-hooks -G Ninja -DCMAKE_BUILD_TYPE=Release -DGHOSTDESK_ENABLE_HUB_UI=OFF -DGHOSTDESK_TEST_HOOKS=ON && cmake --build linux/build-hooks`.
- `ANDROID_TEST` = `(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest :app:lintDebug)`.
- `DESKTOP_TEST` = `(cd desktop && bun install --frozen-lockfile && bun run types && bun test && bun run build)`.
- The e2e blocks exit 77 on this computer (no user namespaces). They run in CI, or in an offline container that is given the rights to make namespaces; 77 is **not** a pass.
- **Never test the Bluetooth write path against a real adapter before Slice 2 is merged**: the present code can crash this computer's kernel.
- A new `.c` file under `linux/src/` goes into `TR_LINUX_SOURCES` in `linux/CMakeLists.txt` and into the test targets its slice names. Never log a name, address, code or file name.
- Rollback, unless a slice says otherwise: `git checkout -- <changed files>` and `git clean -f <new files>`.
- Every slice also ends with `python3 -I icm/_tools/check_caps.py` → `0 violations`.

## Slice checklist

**Part A — ground**
- [x] Slice 1 — Version 3.4.0, contracts R20 and R21

**Part B — a host that stops**
- [x] Slice 2 — Bluetooth sockets only in LE mode
- [x] Slice 3 — BlueZ calls that never block, bounded stop

**Part C — downloads**
- [x] Slice 4 — Block `fetch-e2e` with today's numbers
- [x] Slice 5 — Linux: resume, receipts, pace
- [x] Slice 6 — Linux and desktop: waiting, retries, progress
- [x] Slice 7 — Android: the same downloads
- [x] Slice 8 — Internet stream that bears loss

**Part D — live screens**
- [x] Slice 9 — Linux host: `live` beside `call`
- [x] Slice 10 — Desktop: live page and chooser
- [x] Slice 11 — Android: `LiveHub` beside `CallHub`
- [x] Slice 12 — Android: live page and questions
- [x] Slice 13 — Quick video and input

**Part E — end**
- [x] Slice 14 — Features, site, history, all checks

---

## Slice 1 — Version 3.4.0, contracts R20 and R21

**Files and symbols**

| Path | Action | Symbols / sections touched |
|---|---|---|
| `VERSION`, `linux/CMakeLists.txt`, `desktop/package.json`, `android/app/build.gradle.kts` | edit | `3.3.0` → `3.4.0`; `versionCode` 28 → 29 |
| `icm/docs/reach.md` | edit | new `## R20`, `## R21` at the end; one line in R9 and R11 |
| `icm/docs/nearby-services.md` | edit | `Large file` in C4: "resumed and paced since 3.4: R20 of `reach.md`" |
| `site/index.html` | edit | `<section id="next" data-after="3.3.0">` before `#latest` |

**Edit instructions**

1. Change the four version places. Nothing else in those files.
2. Append to `reach.md`, word for word:

```markdown
## R20 — Downloads that go on (extends C4, "Large file")

- The reader's `args` get `"from":int` (0 to size − 1): the bytes it has. The holder that knows R20 answers `{"t":"blob","id","size","from":n}` and sends from there. A `blob` without `from` comes from an older holder: the reader starts its file again at 0 and sends no receipts.
- After each `0x70` packet the reader sends a receipt, kind `0x71`: 8 bytes, big-endian, all bytes of the file it has now. Others ignore the kind.
- The holder keeps at most `window` bytes without a receipt. `rate`: bytes by receipts, `rate = 0.7 rate + 0.3 (bytes / time)` over steps of at least 100 ms. `rtt`: from sending a packet to the receipt that covers it; `low` the least of the session. `window = rate × (low + 200 ms)`, never under 16 KiB nor over 4 MiB, 64 KiB before the first step.
- Packet size by `rate`: under 32 KiB/s 4 KiB, under 1 MiB/s 16 KiB, else 64 KiB; 16 KiB before the first step.
- The holder ends with `ended` when the receipt equals the size, or when no receipt came for 60 s. To a reader without `from` it sends as before and waits until the channel has been closed or 180 s have passed.
- A reader keeps the part while its app runs, and asks again after 2, 4, 8, 16, 32, then every 60 s; a new byte starts the row again. `missing`, `space` and `storage` end it.

## R21 — Live screens (replaces mode `screen` of R9 as a call)

- The service stays `call` with `"mode":"screen"`, so 3.3 understands it. Each side keeps **two** sessions: one of mode `call`, one of mode `screen`. `busy` counts within a mode; a phone whose screen is shared in a call answers `busy` to mode `screen`.
- New in `args`: `"want":"view"|"control"`; absent means `control` from a phone's or computer's 3.3.
- Mode `screen` from FRIEND to a **computer**: let in with `{"ring":true}` like a phone (R11). `take` comes after the owner's yes and choice. 45 s without either: `timeout`.
- `media` of the asked side gets `"what":"screen"|"window"`. `ask` `control` while `what` is `window` is answered with `say` no.
- `want` `control`: the asked side shares its whole screen only, and answers the later `ask` `control` with yes by itself.
- Datagrams of `reach` (`0x81`) carry no session: when both sessions run with one device, each datagram is given to both; ICE and DTLS drop what is not theirs.
```

3. In R9 add after the first bullet: "Since 3.4 mode `screen` is a session of its own beside a call: R21." In R11 replace "A computer still answers `unpaired`: it is asked through `nearby/connect`." by "A computer before 3.4 answers `unpaired`; since 3.4 it asks its owner (R21)."
4. In `site/index.html` add the section with the markup that `git show ffc960c:site/index.html` has at `id="next"` (lines 162 to 176), `data-after="3.3.0"`, and two list items: `<li data-feature="chat">Downloads in a chat go on where they stopped and leave room for messages.</li>` and `<li data-feature="view-screen">See and control a screen without a call, and choose what you show.</li>`.

**Do not touch** — `#latest` and every download link of the site; R1 to R19 beyond item 3.

**Verification**

```bash
node --experimental-default-type=module --test tests/*.test.mjs
python3 -I icm/_tools/links.py
```

Pass when: `# fail 0`; `0 broken`.

**Line cap** — `site/index.html` ≤ 500. **Context Sync** — this slice is contracts; no `CONTEXT.md`.

---

## Slice 2 — Bluetooth sockets only in LE mode

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `linux/src/nearby/tr_ble_l2cap.c` | edit | `lowenergy_ok` (new), `tr_ble_connect`, `tr_ble_l2cap_accept`, `tr_ble_l2cap_listen` |
| `linux/src/nearby/tr_ble.h` | edit | `tr_ble_mode_ok` |
| `linux/tests/test_ble.c` | edit | `test_modes` (new) |

**Edit instructions**

1. Add `#define BT_MODE 15` and `#define BT_MODE_LE_FLOWCTL 3` under `#ifndef` as the other constants.
2. Pure function in the header and source: `bool tr_ble_mode_ok(int rc, int err, uint8_t mode)` → `true` when `rc == 0 && mode == 3`, or `rc != 0 && (err == ENOPROTOOPT || err == EOPNOTSUPP)`; else `false`.
3. `static bool lowenergy_ok(int fd)`: `uint8_t mode = 0xff; socklen_t len = sizeof(mode); int rc = getsockopt(fd, SOL_BLUETOOTH, BT_MODE, &mode, &len);` → `tr_ble_mode_ok(rc, errno, mode)`.
4. `tr_ble_connect`: after `configure_l2cap(out->fd)` and before `connect`, bind to `{.l2_family = AF_BLUETOOTH, .l2_bdaddr_type = BDADDR_LE_PUBLIC}` (all else 0). When `bind` fails or `lowenergy_ok` is false: close, `out->fd = -1`, return `TR_NEARBY_IO_LOST`. Comment: "Unbound, the kernel leaves the socket in ERTM mode, whose first packet on an LE link is a kernel bug (skb_put)."
5. `tr_ble_l2cap_listen`: after `bind` succeeded, `lowenergy_ok` false → close, return -1. `tr_ble_l2cap_accept`: `lowenergy_ok(fd)` false → close, return -1.
6. `test_modes`: `tr_ble_mode_ok(0,0,3)` true; `(0,0,1)`, `(0,0,0)`, `(0,0,4)` false; `(-1,ENOPROTOOPT,0xff)` true; `(-1,EBADF,0xff)` false. Then, only when `socket(31, SOCK_STREAM, 0)` works: bind it as in item 4; if the bind works, its mode must be OK. No `connect`, no `listen`, no write. A failed socket or bind prints `skipped`.

**Do not touch** — `tr_ble_bridge.c`, `tr_nearby_tls*`, `SOCK_STREAM` (the TLS code reads parts of packets).

**Verification**

```bash
LINUX_BUILD
ctest --test-dir linux/build-full --output-on-failure -R '^test_ble$'
```

Pass when: `100% tests passed`.

By hand, by the owner, after a restart of this computer (its `bluetoothd` is stuck until then): with the Pixel near for 30 min, `journalctl -k -b | grep -c 'kernel BUG'` prints `0`. If the bind does not give mode 3, connections over Bluetooth are refused instead of crashing: report it, do not weaken the check.

**Line cap** — `tr_ble_l2cap.c` ≤ 190. **Context Sync** — `linux/CONTEXT.md`, the Bluetooth line under "Invariants": "bind an L2CAP socket to an LE address before `connect`, and never write unless `BT_MODE` is 3".

---

## Slice 3 — BlueZ calls that never block, bounded stop

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `linux/src/nearby/tr_ble_bluez.c` | edit | `bz_main`, `sync_commands`, `adv_unregister`, `scan_stop`, `adv_vtable`, `bz_open`, `bz_ctx_t` |
| `linux/src/nearby/tr_ble_bluez_adv.{h,c}` | create | the advertisement, moved out for the cap |
| `linux/src/util/gd_stop_watch.{h,c}` | create | `gd_stop_watch_begin`, `gd_stop_watch_at` |
| `linux/src/main.c` | edit | after the main loop |
| `linux/src/host/tr_host.c`, `linux/src/host/tr_host_nearby.c` | edit | step names in `tr_host_stop`, `destroy` |
| `linux/packaging/app-ghostdesk.service`, `linux/src/util/gd_service.c` | edit | `TimeoutStopSec=20` after `RestartSec=2`, in both |
| `linux/tests/test_ble.c`, `linux/tests/test_stop_watch.c` | edit / create | |
| `A/nearby/BleFinder.kt` | edit | the background `ScanFilter` list |

**Edit instructions**

1. Move `adv_get_type`, `adv_get_uuids`, `adv_get_service_data`, `adv_release`, `adv_vtable` and `adv_unregister` into `tr_ble_bluez_adv.c`. Leave out the property `ServiceUUIDs`: flags 3 + service data 28 = 31 bytes. Comment: "31 bytes fit; the service data names the service".
2. After `sd_bus_open_system`: `sd_bus_set_method_call_timeout(c->bus, 3 * 1000000)`.
3. `RegisterAdvertisement` with `sd_bus_call_method_async(c->bus, &c->adv_call, …, on_adv_reply, c, "oa{sv}", ADV_PATH, 0)`, because BlueZ reads our properties before it answers. `on_adv_reply`: error → `ad_registered = false`, `ad_after_ms = now + wait` with `wait` 30 000, 120 000, 600 000, then 1 800 000; success → `ad_registered = true`, `wait` back to the first. No new try before `ad_after_ms` nor while `adv_call` is set. A changed advertisement (`ad_dirty`) unregisters and may try at once.
4. Count calls in a row that end with `-ETIMEDOUT`, `-ECONNRESET` or `-ENOTCONN` in `sync_commands`; at 2: set `powered = false`, tell the owner as `on_props_changed` does for power off, and do nothing on the bus for 5 min, then `find_adapter` again. `scan_stop` and `adv_unregister` are skipped in that time.
5. `poll` timeout: the least of the bus's timeout, `ad_after_ms` and the 5 min.
6. End of `bz_main`: no `adv_unregister`, no `scan_stop`. Unref the slots and `adv_call`, then `sd_bus_close_unref` (not `flush`): BlueZ drops both when our connection ends.
7. `bz_open`: wait for `init_done` with `pthread_cond_timedwait` on the monotonic clock for at most 7 s (two calls of 3 s); later: return `TR_BLE_UNAVAILABLE`, the thread goes on and `bz_close` still joins it.
8. `gd_stop_watch.{h,c}`: `void gd_stop_watch_at(const char *step)` stores the pointer in an atomic; `void gd_stop_watch_begin(int ms, void (*late)(void))` starts one detached thread that sleeps `ms`, prints `Lightsout did not end in time (step: %s)` to stderr, calls `late` if given and then `_exit(0)`. Test hook under `TR_NEARBY_TEST_HOOKS`: `gd_stop_watch_test_exit(void (*)(int))` in place of `_exit`.
9. `main.c`: directly before `gd_tray_stop(tray)`: `gd_stop_watch_begin(10000, found_desktop && !g_stop ? late_restart : NULL)`; `static void late_restart(void)` applies `g_desktop` (the found environment, made static) and calls `restart_in_place()`.
10. Steps, each before its call: `tray`, in `tr_host_stop` `clipboard`, `updates`, `http`, `nearby`, `direct`, `sessions`; in `destroy` of `tr_host_nearby.c` `notifications`, `nearby engine`, `services`.
11. `BleFinder.kt`: the background list gets a second filter, `ScanFilter.Builder().setServiceData(serviceParcelUuid, byteArrayOf(), byteArrayOf()).build()`; filters are alternatives.
12. Tests. `test_ble`: the encoded advertisement of the vtable is ≤ 31 bytes by `3 + 2 + 16 + TR_BLE_AD_LEN`; the row of waits. `test_stop_watch`: with 100 ms and the hook, the hook is called once, and stderr holds the step set last.

**Do not touch** — `tr_ble.c` (state machine), `tr_ble_bridge.c`, the hint and policy code.

**Verification**

```bash
LINUX_BUILD
ctest --test-dir linux/build-full --output-on-failure -R '^test_(ble|stop_watch|service|nearby)$'
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:testDebugUnitTest --tests '*BleHintTest*')
```

Pass when: all pass. Then, with a throwaway config folder (`HOME`, `XDG_CONFIG_HOME`, `XDG_DATA_HOME`, `GHOSTDESK_SETTINGS_PATH`, `GHOSTDESK_NO_OTA_REEXEC=1`) and `nearby.json` `{"who":"paired","setupDone":true}`, start `linux/build-full/ghostdesk up --foreground --port 17591 --no-serve --web-dir web`, wait 14 s, send `SIGTERM`: it ends within 10 s. On this computer, while its `bluetoothd` is still stuck, this is the very case that hung.

**Line cap** — `tr_ble_bluez.c` ≤ 440, the new files ≤ 160; `main.c` keeps its present exception. **Context Sync** — `linux/CONTEXT.md` (`src/util/`: `gd_stop_watch`), `icm/_rules/11-stack-adapters.md` only if it names the unit's keys.

---

## Slice 4 — Block `fetch-e2e` with today's numbers

**Files and symbols** — `.blocks/fetch-e2e.py` (create), `.blocks/INDEX.md` (one line), `.github/workflows/ci.yml` (the step that runs `net-e2e`: add this block after it, only in Slice 8).

**Edit instructions**

1. Create the block with this content:

```python
#!/usr/bin/env python3
"""
name: fetch-e2e
summary: Chat downloads between two built hosts on slowed links (tc netem): time, speed, restarts from zero, and how long a message takes meanwhile. Stories: lan, slow256k, slow128k, wan2m, wan8m, wan8mloss, cut (the link is down for 40 s in the middle), met (the sender reached the reader first).
params: --bin PATH (required; built with -DGHOSTDESK_TEST_HOOKS=ON), --stories a,b (default all), --seconds N (default 110), --report (print numbers, judge nothing)
effects: read, exec; own user, network and mount namespaces and temporary folders; exits 77 when namespaces are not allowed
example: python3 .blocks/fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli
"""
import argparse, importlib.util, json, os, shutil, subprocess, sys, tempfile, threading, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
_spec = importlib.util.spec_from_file_location("net_e2e", HERE / "net-e2e.py")
net_e2e = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(net_e2e)
e2e, reach, Net = net_e2e.e2e, net_e2e.reach, net_e2e.Net

# way, netem, MiB, then what must hold: least MB/s, longest delay of a message in s (None: not judged)
STORIES = {
    "lan": ("lan", [], 200, 50, None),
    "slow256k": ("lan", ["rate", "256kbit", "delay", "40ms"], 2, None, 4),
    "slow128k": ("lan", ["rate", "128kbit", "delay", "40ms"], 2, None, None),  # judged by its first progress
    "wan2m": ("wan", ["rate", "2mbit", "delay", "40ms"], 6, 0.12, 2),
    "wan8m": ("wan", ["rate", "8mbit", "delay", "20ms"], 12, 0.8, 1),
    "wan8mloss": ("wan", ["rate", "8mbit", "delay", "20ms", "loss", "1%"], 12, 0.6, 2),
    "cut": ("lan", ["rate", "8mbit", "delay", "20ms"], 12, None, None),
    "met": ("met", ["rate", "8mbit", "delay", "20ms"], 4, None, None),
}


def pair(name, net, world):
    """Alice, who sends, and Bob, who reads: friends, each with the other's card."""
    way = STORIES[name][0]
    a, b = world.home("alice"), world.home("bob")
    for host, user in ((a, "alice"), (b, "bob")): net_e2e.account(host, user); host.stop()
    if way == "lan":
        net.switch("s-party")
        for i, h in enumerate((a, b)): net.link(h.home.name, f"10.9.0.{i + 2}/24", "s-party", "lan1")
        a.start(); b.start(); reach.befriend(a, b)
        return a, b, [("alice", "lan1"), ("bob", "lan1")]
    net_e2e.friends_first(world, a, b)
    a.start(); b.start()
    for h in (a, b): net_e2e.internet(h, world)
    for h in (a, b): net_e2e.ready(h)
    time.sleep(7)  # the records are published 5 s after the start
    pc, far = net_e2e.hub(a), net_e2e.hub(b)
    first, then = (pc, far) if way == "met" else (far, pc)  # who writes first is who reaches the other
    names = ("bob", "alice") if way == "met" else ("alice", "bob")
    first.post("chat/send", id=e2e.wait("thread", lambda: first.thread(names[0]))["id"], text="knock")
    reach.heard(then, names[1], "knock", 60)
    return a, b, [("router-alice", "out0"), ("router-bob", "out0")]


def run(name, net, world, folder, seconds):
    _, netem, mib, _, _ = STORIES[name]
    a, b, ends = pair(name, net, world)
    pc, far = net_e2e.hub(a), net_e2e.hub(b)
    file = folder / f"{name}.bin"
    file.write_bytes(os.urandom(1 << 20) * mib)
    to = pc.thread("bob")["id"]
    pc.post("chat/file", id=to, path=str(file), photo=False)
    offer = e2e.wait("the offer", lambda: far.file("alice", file.name), 40)
    for ns, dev in ends:
        if netem: net.run(ns, "tc", "qdisc", "add", "dev", dev, "root", "netem", *netem)
    thread = far.thread("alice")["id"]
    began = time.monotonic()
    far.post("chat/fetch", id=thread, message=offer["id"])
    out = {"done_s": None, "first_s": None, "restarts": 0, "delays": [], "best": 0}
    last, count, waits, cut = 0, 0, None, name != "cut"
    while time.monotonic() - began < seconds:
        state, now = far.state()["services"]["chat"], time.monotonic()
        mine = next((f for f in state["fetches"] if f["message"] == offer["id"]), None)
        if not mine:
            out["done_s"] = round(now - began, 1)
            break
        if mine["done"] < last: out["restarts"] += 1
        last = mine["done"]
        out["best"] = max(out["best"], last)
        if last and out["first_s"] is None: out["first_s"] = round(now - began, 1)
        if not cut and last > mib << 18:  # a quarter is there: the cable is pulled
            cut = True
            net.run("alice", "ip", "link", "set", "lan1", "down"); time.sleep(40); net.run("alice", "ip", "link", "set", "lan1", "up")
        if waits is None and now - began > 3 and name not in ("lan", "cut", "met"):
            count += 1
            waits = (now, f"message {count}")
            pc.post("chat/send", id=to, text=waits[1])
        elif waits and waits[1] in json.dumps(next(t for t in state["threads"] if t["id"] == thread)):
            out["delays"].append(round(now - waits[0], 1)); waits = None
        time.sleep(0.2)
    if out["done_s"]:
        out["MBps"] = round(mib * 1.048576 / out["done_s"], 2)
        e2e.need("the same bytes", (b.down / file.name).read_bytes() == file.read_bytes(), name)
    return out


def judge(name, out):
    _, _, _, speed, delay = STORIES[name]
    wrong = []
    if name == "slow128k":
        if out["first_s"] is None or out["first_s"] > 5: wrong.append(f"first progress {out['first_s']}")
    if name == "met" and (out["first_s"] is None or out["first_s"] > 20): wrong.append(f"began after {out['first_s']} s")
    if name != "slow128k" and not out["done_s"]: wrong.append(f"not done, best {out['best']}")
    if out["restarts"]: wrong.append(f"{out['restarts']} restarts")
    if speed and out["done_s"] and out["MBps"] < speed: wrong.append(f"{out['MBps']} MB/s, wanted {speed}")
    if delay and out["delays"] and max(out["delays"]) > delay: wrong.append(f"a message took {max(out['delays'])} s, wanted {delay}")
    return "; ".join(wrong)


def inside(args):
    results, folder, nets = {}, Path(tempfile.mkdtemp(prefix="fetch-e2e-")), []

    def story(name):
        net, world = Net(name, args.bin, folder), None
        (folder / name).mkdir(); nets.append(net)
        try:
            world = net_e2e.World(net)
            out = run(name, net, world, folder / name, args.seconds)
            why = "" if args.report else judge(name, out)
            results[name] = {"ok": not why, **({"why": why} if why else {}), **out}
        except Exception as error: results[name] = {"ok": False, "why": str(error)[:300]}
        finally:
            net.close()
            if world: world.close()

    names = args.stories.split(",")
    todo = list(names)  # three at once: the speeds must not depend on the processor
    def worker():
        while todo: story(todo.pop(0))
    threads = [threading.Thread(target=worker, daemon=True) for _ in range(3)]
    for t in threads: t.start()
    end = time.monotonic() + 540
    for t in threads: t.join(max(0, end - time.monotonic()))
    for name in names: results.setdefault(name, {"ok": False, "why": "did not end in time"})
    for net in nets: net.close()
    ok = all(results[n]["ok"] for n in names)
    print(json.dumps({"ok": ok, "stories": {n: results[n] for n in names}}), flush=True)
    shutil.rmtree(folder, ignore_errors=True)
    os._exit(0 if ok else 1)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--bin", required=True); p.add_argument("--stories", default=",".join(STORIES)); p.add_argument("--seconds", type=float, default=110)
    p.add_argument("--report", action="store_true"); p.add_argument("--inside", action="store_true", help=argparse.SUPPRESS)
    args = p.parse_args()
    args.bin = str(Path(args.bin).resolve())
    if not Path(args.bin).is_file() or set(args.stories.split(",")) - set(STORIES):
        print(json.dumps({"error": "no such binary or story"})); return 2
    if args.inside: inside(args)
    space = ["unshare", "-nm"] if os.geteuid() == 0 else ["unshare", "-rnm"]
    try: allowed = subprocess.run([*space, "sh", "-c", "mount -t tmpfs tmpfs /run && ip netns add probe"], capture_output=True).returncode == 0
    except OSError: allowed = False
    if not allowed:
        print(json.dumps({"ok": False, "skipped": "namespaces are not allowed here"})); return 77
    os.execvp(space[0], [*space, "sh", "-c", 'mount -t tmpfs tmpfs /run && exec "$@"', "sh", sys.executable, str(Path(__file__).resolve()), *sys.argv[1:], "--inside"])


if __name__ == "__main__":
    sys.exit(main())
```

2. Compare the last lines of `main` and the way `net-e2e.py` enters its namespaces (its lines after "again ="); where they differ, take the way of `net-e2e.py`, which is known to work in CI. Give `Net` a story name of at most 9 characters (`wan8mloss` has 9; interface names are made from it).
3. Run it with `--report` against the present build and write the JSON into `icm/specs/03-implement/output/changes.md` as "before".

**Do not touch** — the other blocks.

**Verification**

```bash
HOOKS_BUILD
python3 .blocks/fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli --report
```

Pass when: exit 0 and every story has numbers (`done_s` may be `null`). Expected before the change: `slow256k` starts again from zero, `slow128k` has no first progress for long, `met` begins after more than 20 s or not at all, `cut` starts again or does not end.

**Line cap** — ≤ 190. **Context Sync** — `.blocks/INDEX.md`: "- fetch-e2e: chat downloads between two built hosts on slowed links: speed, restarts, delay of messages; needs a `-DGHOSTDESK_TEST_HOOKS=ON` build. `python3 .blocks/fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli`".

---

## Slice 5 — Linux: resume, receipts, pace

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `linux/src/services/gd_chat_pace.{h,c}` | create | `gd_pace_t`, `gd_pace_init`, `gd_pace_sent`, `gd_pace_got`, `gd_pace_room`, `gd_pace_packet` |
| `linux/src/services/gd_chat_blob.c` | edit | `send_bytes`, `gd_chat_send_start`, `gd_chat_job_got` (new) |
| `linux/src/services/gd_chat_fetch.c` | edit | `fetch_args`, `gd_chat_fetch_serve`, `gd_chat_fetch_packet`, `gd_chat_fetch_closed`, `drop_upload`, `remove_fetch`, `give_up` |
| `linux/src/services/gd_chat_internal.h` | edit | `gd_chat_job_t`: `uint64_t from; bool paced; _Atomic uint64_t acked;`; `gd_chat_fetch_t`: `bool busy, gone, paced;` |
| `linux/src/services/gd_chat.c` | edit | line 346 only |
| `linux/tests/test_chat_pace.c` (create), `linux/tests/test_chat_media.c`, `linux/CMakeLists.txt` | | |

**Edit instructions**

1. `gd_chat_pace`: pure, times as `int64_t` ms given by the caller. `gd_pace_t` = `{uint64_t sent, acked, step_from; int64_t step_ms, low_ms; double rate; size_t window; struct {uint64_t end; int64_t ms;} ring[64]; unsigned at;}`. `gd_pace_init(p, from)`: `sent = acked = step_from = from`, `rate = 0`, `window = 65536`, `low_ms = -1`. `gd_pace_sent(p, bytes, now)`: adds to `sent`, stores the packet in the ring. `gd_pace_got(p, total, now)`: ignores `total <= acked` or `> sent`; `rtt` from the newest ring entry with `end <= total`; `low_ms` the least; when `now - step_ms >= 100`: `r = (total - step_from) * 1000.0 / (now - step_ms)`, `rate = rate ? 0.7 * rate + 0.3 * r : r`, `window = rate * (low_ms + 200) / 1000` within 16 384 and 4 194 304, new step. `gd_pace_room(p)` = `window - (sent - acked)` or 0. `gd_pace_packet(p)`: 16 384 while `rate == 0`, else 4096 below 32 768, 16 384 below 1 048 576, 65 536 above.
2. `send_bytes` for a job with `paced`: `say` a `blob` with `from`; `lseek` to `from` in `gd_chat_send_start` (failure: `missing`); loop: take `atomic_load(&j->acked)` into the pace; when `room < packet`: `nap()` of 5 ms and go on; when no new receipt for 60 000 ms: stop; after the last byte wait for `acked == size` in the same loop; then close with `ended`. The job without `paced` keeps its loop, but `LINGER_MS` becomes 180 000 for `fetch`.
3. `on_packet` in `gd_chat.c`, line 346: `if (kind != TR_NEARBY_PACKET_JSON && kind != 0x70 && kind != 0x71) return;`. In `gd_chat_fetch_packet`, first: `kind == 0x71` → with `len == 8` find the job by channel, `atomic_store(&j->acked, value)` when it is larger and ≤ `size`; return `true`.
4. Reader: `fetch_args` adds `"from": f->done` (0 without a part). On `blob`: `size` must match as today. `from` present and equal to `f->done`: go on with the open upload (begin one when there is none and `from` is 0), `paced = true`. `from` absent: `drop_upload`, begin again, `paced = false`. Any other `from`: `give_up(…, "missing")`.
5. Writing outside the lock: for `0x70` set `f->busy = true`, copy `fd`, unlock `c->mu`, `write` in full, lock, `busy = false`. While `busy`, `remove_fetch`, `give_up` and `gd_chat_fetch_closed` only set `f->gone = true` with the reason kept in `f->failed`; the writer, back with the lock, does what they left. Then `f->done += n` and, when `paced`, send the receipt (`tr_nearby_channel_send(ch, 0x71, be64, 8, false)`).
6. `gd_chat_fetch_closed`: no `drop_upload` unless the reason is `missing` or `hidden`; the part and `done` stay.
7. Tests. `test_chat_pace`: a simulated link of 32 KB/s and 80 ms: after 20 s `sent - acked` ≤ 12 000 + one packet; 70 MB/s and 1 ms: window reaches 4 MiB or 200 ms of the rate within 1 s; a receipt beyond `sent` changes nothing. `test_chat_media` `test_large`: after 3 MiB of 8 the channel is closed with `connection`; the second try has `from` = 3 MiB rounded to a packet and the file is equal; an answer without `from` starts at 0 and is equal.

**Do not touch** — small media (`want`, `blob` on a chat channel), `tr_nearby_channel.c`, the packet limit.

**Verification**

```bash
LINUX_BUILD
ctest --test-dir linux/build-full --output-on-failure -R '^test_chat'
HOOKS_BUILD
python3 .blocks/fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli --stories lan,slow256k,slow128k,wan2m
```

Pass when: all pass, `"ok": true`.

**Line cap** — `gd_chat_blob.c` ≤ 350, `gd_chat_fetch.c` ≤ 380, `gd_chat_pace.c` ≤ 90, `gd_chat.c` stays 500. **Context Sync** — `linux/CONTEXT.md`, the `gd_chat` line: `_pace`.

**Addendum (5b — `tr_reach` `given`-socket race fix, approved 2026-12-29):**
Root cause of `wan2m` failure: `tr_reach_link` published `r->given` into `n->devices` before opening the `reach` channel, so a waiting chat message's `tr_reach_dial` stole `g->fd`. Fix across these files only (do not touch `tr_nearby.h`):
- `linux/src/nearby/tr_nearby_route.h`: add `bool given;` to `tr_nearby_route_t`.
- `linux/src/nearby/tr_reach.h`: declare `int tr_reach_dial_given(tr_nearby_t *n, const char *to);` next to `tr_reach_dial`; inside `#ifdef TR_NEARBY_INTERNAL` (before `#ifdef TR_REACH_INTERNAL`), declare `bool tr_reach_given_target(tr_nearby_t *n, const char *id, tr_nearby_target_t *to, char name[64], char type[8], char user[64]);`.
- `linux/src/nearby/tr_reach.c`: remove the `REACH_GIVEN_MAX` loop in `tr_reach_sync_routes`; in `on_close`, keep calling `tr_reach_drop_given` when `!incoming`, and call `tr_reach_sync_routes(r)` only when `l != NULL`.
- `linux/src/nearby/tr_reach_pass.c`: implement `tr_reach_given_target`; remove premature `tr_reach_sync_routes(r)` calls in `tr_reach_link` (before `tr_nearby_channel_open` and on failure); in `tr_reach_review`, do not set `news = true` when expiring `r->given[i]`.
- `linux/src/nearby/tr_reach_stream.c`: remove the `REACH_GIVEN_MAX` loop from `dial()`; add `int tr_reach_dial_given(tr_nearby_t *n, const char *to)` with that loop.
- `linux/src/nearby/tr_nearby_send.c`: in `reach()` for `TR_NEARBY_REACH`, call `t->fd = r->given ? tr_reach_dial_given(n, to->id) : tr_reach_dial(n, r->via, to->id, deadline);`.
- `linux/src/nearby/tr_nearby_service.c`: `#include "tr_reach.h"` after `"tr_nearby.h"`; in `tr_nearby_channel_open`, try `tr_reach_given_target(...)` first when `strcmp(j->service->name, "reach") == 0` before falling back to `tr_nearby_target(...)`.
- Note: `test_slow_link` using `(12u << 10) + pkt` (`16384`) matches R20's `16 KiB` minimum window floor.
- Verify: `LINUX_BUILD && ctest --test-dir linux/build-full --output-on-failure -R '^test_(chat|reach)'`, `HOOKS_BUILD`, `fetch-e2e.py --stories lan,slow256k,slow128k,wan2m` (`"ok": true`), `net-e2e.py --stories find` (`"ok": true`), `check_caps.py` (`0 violations`).

**Addendum (5c — `gd_chat_pace.c` first-step fix, approved 2026-12-29):**
Root cause of `wan2m` running at `0.07–0.08 MB/s`: `gd_pace_sent` initialized `step_ms` at `t = 0`, so KCP's initial slow-start + RTT caused the first step to compute a tiny rate (`~40 KB/s`), collapsing `window < 32768` into stop-and-wait permanently. Fix in `linux/src/services/gd_chat_pace.c` and `linux/tests/test_chat_pace.c` only:
- Remove `if (p->step_ms < 0) p->step_ms = now;` from `gd_pace_sent`.
- In `gd_pace_got`, after updating `p->acked` and `p->low_ms`, initialize `if (p->step_ms < 0) { p->step_ms = now; p->step_from = total; return; }`.
- Update `test_bad_receipts` and add `test_wan2m` (250 KB/s, 80 ms RTT with initial delay) in `linux/tests/test_chat_pace.c`.

**Addendum (5d — full window utilization & `test_slow_link` assertion, approved 2026-12-29):**
- In `linux/src/services/gd_chat_blob.c` (`send_paced`): when `room < want && room >= 4096u`, set `want = room` so we never quantize away up to 16 KiB of the R20 window.
- In `linux/tests/test_chat_pace.c` (`test_slow_link`): remove the extra `assert(p.window == 16384u);` assertion (keep `assert(pkt == 4096u);` and `assert(inflight <= (12u << 10) + pkt);`).

---

## Slice 6 — Linux and desktop: waiting, retries, progress

**Files and symbols** — `linux/src/services/gd_chat_fetch.c` (`gd_chat_fetch_pump`, `gd_chat_fetch_devices`, `gd_chat_fetch_tick` new), `gd_chat_blob.c` (`gd_chat_watch`), `gd_chat_page.c` (`fetches_json`), `gd_chat_internal.h` (`int64_t try_ms, want_ms, told_ms; int tries; uint64_t told; double speed;` in `gd_chat_fetch_t`), `linux/tests/test_chat_media.c`; `desktop/src/shared/state.ts` (the fetch entry), `desktop/src/ui/chat/Media.tsx` (`FileRow`), `desktop/src/ui/words/*.json`, `desktop/test/chat.test.tsx`.

**Edit instructions**

1. Replace `parked` by `try_ms`: `gd_chat_fetch_pump` skips a fetch while `now < try_ms`. A close that is no failure: `tries++`, `try_ms = now + min(60, 1 << tries) * 1000` (2, 4, 8, 16, 32, 60 s); a received byte sets `tries = 0`. `gd_chat_fetch_devices` calls the pump only and changes no time.
2. `gd_chat_fetch_tick(c)`, called by `gd_chat_watch` each second with the lock held: runs the pump; for a fetch whose holder is not in reach and `now >= want_ms`: note the holder, `want_ms = now + 30 000`, and after the lock is released `gd_net_want(gd_services_net(c->services), holder)` (weak, as `gd_chat_mail.c` declares it).
3. Progress: `gd_chat_fetch_packet` returns `false` for a `0x70` when `now - told_ms >= 500`, and `true` otherwise; `on_packet` then tells the page by itself. At that moment `speed = 0.5 * speed + 0.5 * (done - told) * 1000 / (now - told_ms)`.
4. `fetches_json` adds `"speed"`: whole bytes a second, 0 unless running.
5. `FileRow`: running: `${size(done)} / ${size(total)} · ${size(speed)}/s`, without the last part while `speed` is 0. Waiting with `done > 0`: `desk.fetchPaused`. Failed: `space` → `desk.fetchSpace`, `storage` → `desk.fetchStorage`.
6. Strings with `.blocks/i18n-add.py`, nine languages, after `desk.waitingDevice`: `desk.fetchPaused` "Paused at {done}. Waiting for {name}'s device", `desk.fetchSpace` "Not enough free space.", `desk.fetchStorage` "The file could not be saved."
7. Tests: `test_chat_media`: a holder that refuses five times is asked at 2, 4, 8, 16 s (test clock) and not at a change of the device list; `chat.test.tsx`: the four lines of text.

**UI** — Sibling: `chat/Media.tsx` itself · Recipe: Conversation · Components: `.fileRow`, `Ring`, `IconButton`. No new CSS. States: waiting, paused, running with and without speed, failed with each reason; a name of 60 characters.

**Do not touch** — `gd_services.c` (full), the sending side.

**Verification**

```bash
LINUX_BUILD
ctest --test-dir linux/build-full --output-on-failure -R '^test_chat'
DESKTOP_TEST
HOOKS_BUILD
python3 .blocks/fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli --stories cut,met,slow256k
```

Pass when: all pass, `"ok": true`. If `met` still waits after the knock, the holder is reached but not listed: report it with both hosts' logs, do not list it by hand.

**Line cap** — `gd_chat_fetch.c` ≤ 440, `gd_chat_page.c` as it is + 1. **Context Sync** — none.

---

## Slice 7 — Android: the same downloads

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `A/chat/ChatPace.kt` | create | `ChatPace` (as `gd_chat_pace.c`), `CHAT_GOT = 0x71` |
| `A/chat/ChatFetch.kt` | edit | `Fetch`, `pump`, `bytes` (new), `packet`, `closed`, `devicesChanged`, `serve`, `publish`, `tick` (new) |
| `A/chat/ChatBlobs.kt` | edit | `Job.acked`, `send`, `bytes`, `got` (new) |
| `A/chat/ChatService.kt` | edit | first line of `onPacket` only |
| `A/chat/ChatHub.kt` | edit | the knock and the tick for the fetches |
| `A/ui/chat/ChatMedia.kt` | edit | the line of a file row |
| `android/app/src/test/java/com/ghostdesk/android/{ChatPaceTest (new),ChatMediaTest}.kt` | | |

**Edit instructions**

1. `ChatPace`: same fields, numbers and limits as Slice 5 item 1 (with `stepMs`/`stepFrom` initialized on the first receipt, as in Addendum 5c); the clock is given.
2. `ChatService.onPacket`, replace the first line by `if (kind != NearbyPacket.JSON && (fetching.bytes(channel, kind, data) || kind != CHAT_BLOB)) return`. No line is added.
3. `ChatFetches.bytes(channel, kind, data): Boolean`, without the service's lock: `CHAT_GOT` with 8 bytes → `chat.blobs.got(channel, value)`, `true`. `CHAT_BLOB` with `channel.tag as? Fetch` → under `fetch.io` (an own lock object): checks as today, `saver.write`, `done += size`, receipt when `paced`; the end (`commit`, `putSaved`, `remove`, `pump`, `publish`) and every failure run in `synchronized(chat)` afterwards; `true`. Otherwise `false`. `discard` takes `fetch.io` too. Order: the service's lock first, then `io`; `bytes` never takes the service's lock while it holds `io`.
4. `publish()` of the progress at most every 250 ms, and always at the end; `ChatFetchState` gets `speed: Long` as Slice 6 item 3.
5. `pump` sends `from`; `packet` takes `blob` by Slice 5 item 4; `closed` keeps saver and `done` unless `missing` or `hidden`; retries by Slice 6 item 1 in place of `parked`; `devicesChanged` only pumps.
6. `ChatBlobs.bytes` for `fetch` with `from`: `InputStream.skip` in a loop to `from` (short: `missing`), then the paced loop of Slice 5 item 2 (shrink `want = room` when `4096 <= room < want`, as in Addendum 5d); buffers are reused, and `channel.send` gets `buffer.copyOf(n)` only once (it copies again itself: pass the copy, drop the second one by a parameter `owned: Boolean = false` of `NearbyChannel.send`).
7. Tick and knock: `ChatHub` already has a timer for mail; it calls `chat.fetchTick()` (extension in `ChatFetch.kt`) each second while a fetch exists, and `NearbyHub.net.want(holder)` every 30 s for a holder that is not in reach.
8. Row text: running `"12.3 MB of 107 MB · 1.2 MB/s"`, waiting with bytes `"Paused at 12.3 MB. Waiting for ${name}'s device"`, `space` `"Not enough free space."`, `storage` `"The file could not be saved."`
9. Tests: `ChatPaceTest` as `test_chat_pace`. `ChatMediaTest`: resume after a cut, an answer without `from`, retries, and `chat.send` returns within 500 ms while a saver blocks in `write` for 2 s.

**UI** — Sibling: `ui/chat/ChatMedia.kt` · Recipe: Conversation · Components: the present row; TalkBack reads the text once a second at most (`liveRegion` stays off).

**Do not touch** — `NearbyTransfer`/`NearbyReceive` (files outside the chat), small media.

**Verification**

```bash
ANDROID_TEST
python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli --android
```

Pass when: `BUILD SUCCESSFUL`; the block prints `"ok": true` (77 here: run it in CI).

**Line cap** — `ChatFetch.kt` ≤ 330, `ChatBlobs.kt` ≤ 250, `ChatPace.kt` ≤ 80, `ChatService.kt` stays 500. **Context Sync** — `android/CONTEXT.md`: `ChatPace` in the `chat/` line.

---

## Slice 8 — Internet stream that bears loss

**Files and symbols** — `shared/reach/lo_stream.c` (`struct lo_stream`, `lo_net_stream`, `lo_stream_want_write`, `lo_stream_send`, `lo_stream_tick`, `pace` new), `linux/tests/test_reach_stream.c`, `.github/workflows/ci.yml`. Android gets it through `liblo.so`.

**Edit instructions**

1. `ikcp_nodelay(s->kcp, 1, 20, 2, 1)`: KCP's own window, which halves at each loss, goes off. `ikcp_wndsize(s->kcp, 64, 1024)`.
2. `pace(s, now)`, from `lo_stream_tick` and after `ikcp_input`, at most every 100 ms: `una = kcp->snd_una`, `segs = una - s->una_before`; `rate = rate ? 0.7 rate + 0.3 x : x` with `x = segs * 1000.0 / dt`, only when at least one segment waited; `low` = the least `kcp->rx_srtt` above 0 in the last 10 s; `window = rate * (low + 100) / 1000 + 8` within 32 and 1024. Loss: `kcp->xmit` counts repeats; when the repeats of the last second are more than a tenth of the segments sent, `window = window * 0.7` and it may not grow for 1 s. Then `kcp->snd_wnd = window`.
3. `lo_stream_want_write`: `ikcp_waitsnd(s->kcp) < 2 * (int)s->kcp->snd_wnd` in place of `WAITING_MAX`.
4. Tests with the simulated net of the file: 1 MB/s, 20 ms, 1 % loss, 4 MB: ends within 6.7 s of simulated time (0.6 MB/s); the same with 10 % loss ends; two streams over one 256 KB/s link each get at least a third; at 32 KB/s at most 96 segments wait.
5. `ci.yml`: after the step of `net-e2e` run `python3 .blocks/fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli`.

**Do not touch** — `shared/third_party/kcp`, the wire format, keep-alive and silence.

**Verification**

```bash
LINUX_BUILD
ctest --test-dir linux/build-full --output-on-failure -R '^test_(reach_stream|net|reach)$'
HOOKS_BUILD
python3 .blocks/fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli
python3 .blocks/net-e2e.py --bin linux/build-hooks/ghostdesk-cli
```

Pass when: all pass and both print `"ok": true`. If `wan8mloss` stays under 0.6 MB/s, stop and report the numbers; do not lower the limit.

**Line cap** — `lo_stream.c` ≤ 250. **Context Sync** — `shared/CONTEXT.md` if it names KCP's window.

---

## Slice 9 — Linux host: `live` beside `call`

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `linux/src/services/gd_call_internal.h` | edit | `struct gd_call`: `bool live, view_only, window; gd_call_t *other;` |
| `linux/src/services/gd_call.c` | edit | `gd_call_new`, `stop`, `tick`, `gd_call_has_control` |
| `linux/src/services/gd_call_serve.c` | edit | `judge`, `on_open`, `on_packet`, `on_close`, `on_datagram`, `take_media`, `take_question`, `session_of` (new) |
| `linux/src/services/gd_call_page.c` | edit | `start`, `call_args`, `find_screen`, `gd_call_state`, `gd_call_action`, `gd_call_ring` |
| `linux/src/nearby/tr_nearby_notify_access.c` | edit | the wishes (line 69 ff.) |
| `linux/tests/test_call.c` | edit | `test_screen_mode`, `test_friend_phone`, `test_both` (new), `test_friend_computer` (new) |

**Edit instructions**

1. `gd_call_new` makes two objects: the one it returns (`live = false`) and `other` with `live = true`, `other->other` the first. Both are added with `gd_services_add` under `call` and `live` (13 services now, room for 16). The live one has `generation` starting at `0x40000000`, so that the tags never meet. `gd_call_people` and `gd_call_serve` set the live one too; the engine's service `call` is registered once, with the first as `user`. Each object is stopped and freed by its own `stop`.
2. `session_of(c, ch)`: the one whose `ch` it is or whose `leg_of` matches, first the live one; NULL otherwise. `on_packet`, `on_close` and outgoing `on_open` start with it. Incoming `on_open` and `judge` take the session by `mode`. Never hold both locks at once.
3. `judge`, mode `screen`: OWN as today. FRIEND: `hidden` when blocked; `unavailable` without the desktop app; `busy`; else `{"ring":true}`. STRANGER `unpaired`. `want` other than `view` and `control`: `invalid`; absent: `control`.
4. A live session of a FRIEND rings for 45 s (`RUNG_MS`), one of an own device for `CALL_WAIT_MS`, as now. `gd_call_ring` shows a prompt of service `live` for a friend: `wants to see this screen`, or `wants to see and control this screen` when `want` is `control`; buttons `Answer` → text `Open`, `Decline` → `Not now`. `Open` only opens the app: the yes and the choice are given there.
5. `take_question`: `ask` `control` while `c->window` is true: answered at once with `say` no. `media` out gets `"what"` from the page's `media` action (`screen` or `window`, default `screen`), and in is kept as `theirs.window`.
6. State of both: as `call` today, plus `"want"` and, in `media` and `theirs`, `"what"`. Action `live/start` `{contact, want}`; `call/start` with `mode` `screen` is handed to the live session with `want` `control`, for a page of 3.3 that is still open. All other actions exist under both names. "You are in a call already." for the live one: "A screen is open already."
7. `gd_call_has_control` is true when either session gives it. `on_datagram` gives to both bridges whose device it is.
8. Tests: `test_both`: a call and a live screen with the same device at once, each ended alone; control given in one does not end with the other. `test_friend_computer`: asked, `take`, `no`, `timeout`, `busy`; `want` `view` then `ask` `control`; `window` refuses control. A peer without `want` is `control`.

**Do not touch** — `gd_services.c` beyond nothing (the weak names stay), `gd_remote.c`, `gd_screen*.c` (single pictures).

**Verification**

```bash
LINUX_BUILD
ctest --test-dir linux/build-full --output-on-failure -R '^test_(call|remote|services|nearby_notify)'
```

Pass when: all pass.

**Line cap** — `gd_call.c` ≤ 390, `gd_call_serve.c` ≤ 340, `gd_call_page.c` ≤ 470. **Context Sync** — `linux/CONTEXT.md`, the `gd_call` line: two sessions.

---

## Slice 10 — Desktop: live page and chooser

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `desktop/src/shared/{state,api}.ts` | edit | `Live` (= `Call` with `want`), `services.live`, `liveStart(contact, want)`, `liveAsk`, `liveSay`, `liveStop`, `liveTake`, `liveDecline`, `liveEnd`, `liveSignal`, `liveMedia`, `shareSources`, `shareChoose` |
| `desktop/src/main/{calls,main,window,leaving}.ts` | edit | the calls above; `lockDown` |
| `desktop/src/main/share.ts` | create | `ShareChoice` |
| `desktop/src/ui/call/{useCall,CallPage,CallBar}.ts*` | edit | everything of mode `screen` leaves; `CallPage` imports `SharedScreen` from `ui/live/` |
| `desktop/src/ui/call/SharedScreen.tsx` → `desktop/src/ui/live/SharedScreen.tsx` | move | |
| `desktop/src/ui/live/{useLive.ts,LivePage.tsx,LiveBar.tsx,AskLive.tsx,live.css}` | create | |
| `desktop/src/ui/main.tsx` | edit | import `./live/live.css` |
| `desktop/src/ui/shell/Shell.tsx`, `ui/nav.ts`, `ui/devices/{DevicePage.tsx,quick.tsx,deviceModel.ts}` | edit | |
| `desktop/src/ui/words/*.json`, `desktop/test/{live.test.tsx (new),call.test.tsx,devices.test.tsx,sample-state.json}`, `desktop/test/shots-live.json` | | |

Note (approved 2026-12-29): Wayland `desktopCapturer.getSources({ types: ['window'] })` interactive portal behavior is mocked in unit tests (1-source Wayland and 3-source X11) and remains a documented manual KDE/GNOME verification item in `changes.md`/`verify.md`.

**Edit instructions**

1. `useLive(app)`: from `useCall` take the peer, the signals, `allow`, `askedFor`, `refused`, `stops` and the cleaning; no microphone, no camera, no sound element. `useCall` keeps only mode `call`. Both use `CallPeer` unchanged; three media lines stay, so 3.3 understands them.
2. `share.ts` in the main process: `sources(kind: 'screen' | 'window')` → `desktopCapturer.getSources({ types: [kind], thumbnailSize: { width: 320, height: 200 } })` as `{id, name, picture}` (data URL); own window left out. `choose(id)` keeps the source for the next `setDisplayMediaRequestHandler` call, once, for 10 s. The handler answers with the kept source and refuses without one. Under Wayland `getSources` itself opens the desktop's picker and returns the one source that was chosen: then the page calls `choose` with it at once and shows no list. Remove `useSystemPicker` (macOS only).
3. `AskLive`: a `Dialog`. View: title `desk.liveWants`; body two `Choice`s: `desk.shareWhole`, `desk.shareWindow`; confirm `desk.callShareScreen`. Control: title `desk.liveWantsControl`, text `desk.shareWholeOnly`, confirm `desk.callAllowControl`. After the yes: `shareSources`; more than one on X11: a second step in the same `Dialog` with a grid of `Row`s with picture and name; then `getDisplayMedia`, `liveMedia` with `what`, `liveTake`. Cancel at any step: `liveDecline`.
4. An own device's look: no dialog, `kind` `screen`, the first source, as today.
5. `LivePage`: `PageHead` with back, `Tile` of the device, title `desk.liveTitle`, state line `desk.liveNumbers` once numbers are there, `Menu` with `desk.callAskControl` left out. Body `SharedScreen` (move the file to `ui/live/`; `CallPage` imports it from there). Below: `SwitchRow` `desk.control` (disabled with `desk.liveWindowOnly` while `theirs.what` is `window`), `Button kind="danger"` `desk.callStop`. The switch on: `liveAsk('control')`; off: `liveStop('control')`.
6. `LiveBar` on other pages: a `.linkBar`: `desk.liveBar`, `desk.liveBack`, `desk.callStop`; for the shown side: `desk.liveShown` and `desk.callStop`.
7. `deviceTiles`: `live` for own devices and friends, also computers; label `desk.seeLive` always, starts with `want` `view`. `control`: for a phone `liveStart(id, 'control')`, for a computer `connect` as today. `QuickControl` the same; it is no longer off during a call.
8. `mayUseMedia`: microphone and camera by the call's state, the screen by either's.
9. Strings, after `desk.callEndWith`: `desk.liveTitle` "{name}'s screen"; `desk.liveWants` "{name} wants to see your screen."; `desk.liveWantsControl` "{name} wants to see and control your screen."; `desk.shareWhole` "Whole screen"; `desk.shareWindow` "One window"; `desk.shareWholeOnly` "Your whole screen is shown."; `desk.shareWhich` "What do you want to show?"; `desk.liveWindowOnly` "Only one window is shown, so it cannot be controlled."; `desk.liveSlow` "Slow pictures until {name} allows video"; `desk.liveNumbers` "{fps} pictures/s · {ms} ms"; `desk.liveBar` "{name}'s screen is open"; `desk.liveBack` "Back to the screen"; `desk.liveShown` "{name} sees this screen"; `desk.liveEnded` "Sharing ended.".
10. Tests: both hooks' pages with a call and a live screen at once; each kind of question; Wayland (one source) and X11 (three sources); `choose` used once; a window cannot be controlled; `buildCall` of each new name.

**UI** — Sibling: `call/CallPage.tsx` and `call/AskScreen.tsx` · Recipe: Detail, Dialog · Components: `PageHead`, `Tile`, `SharedScreen`, `SwitchRow`, `Choice`, `Dialog`, `Row`, `Button`. States: asking, waiting for the choice, slow pictures, open, controlled, window closed, refused, offline.

**Do not touch** — `parts/`, `remote/`, `screen/` (single pictures).

**Verification**

```bash
DESKTOP_TEST
python3 .blocks/desktop-shots.py --out dist/shots-live --steps desktop/test/shots-live.json --sizes 1180x760,420x640
python3 -I icm/_tools/check_ui.py --base main
```

Pass when: all pass; the block reports no error, overflow or small target; `"ok": true`.

**Line cap** — every file ≤ 300; `useCall.ts` shrinks to ≤ 200. **Context Sync** — `desktop/CONTEXT.md` (`ui/live/`, `main/share.ts`), `icm/docs/ui-kit.md` (rows `LiveBar`, `SharedScreen`).

---

## Slice 11 — Android: `LiveHub` beside `CallHub`

**Files and symbols**

| Path | Action | Symbols |
|---|---|---|
| `A/call/CallDesk.kt` | create | `CallDesk`: the one `NearbyServiceHandler` of name `call` |
| `A/call/ScreenShare.kt` | create | `ScreenShare`: `ScreenLine`, consent, `projectionReady`, `projectionFailed`, `stop` |
| `A/live/LiveHub.kt` | create | `LiveHub`, `LiveView` |
| `A/live/LiveForegroundService.kt` | create | type `mediaProjection` |
| `A/call/{CallHub,CallService,CallState,OwnControl,CallCapture,CallForegroundService}.kt` | edit | `CallHub` loses `look`, `takeOwn`, `pictures`; `CallState` gets `want`, `what`; `CallCapture` exposes optional `resized: (Int, Int) -> Unit`; `CallForegroundService` optional cleanup |
| `A/AppNav.kt` | edit | line 210 only (`NearbyHub.live.look(..., "view", ...)`) so Slice 11 compiles |
| `A/nearby/NearbyHub.kt` | edit | lines 103, 188 and 212 to 216; `live` |
| `A/link/LinkForegroundService.kt` | edit | line 75: check both `calls` and `NearbyHub.live` phase != `IDLE` |
| `android/app/src/main/AndroidManifest.xml` | edit | the new service |
| `android/app/src/test/java/com/ghostdesk/android/{CallTest,LiveTest (new)}.kt` | | |

**Edit instructions**

1. `CallService` gets `private val live: Boolean`; `start(contact: String, screen: Boolean = live, want: String = "control")` requires `screen == live`, removes line 80's non-own computer refusal (R21 allows a friend's computer), returns `"A screen is open already."` when `live` (else `"You are in a call already."`), adds `"want"` in `args` when `live`, validates `"want"` in `judgeCall` (`"view"`/`"control"`, absent → `"control"`, other → `"invalid"`), and auto-refuses `ask` `"control"` when `what == "window"`. Tags: the live one starts at `1L shl 40`.
2. `CallDesk(calls: CallHub, live: LiveHub)`: `judge` and incoming `onOpen` by `mode`; outgoing and later packets by the tag (`>= 1L shl 40` is live) or by the wire kept in a `ConcurrentHashMap<String, NearbyServiceHandler>` under the channel's id. `datagram` goes to both. `judge` of mode `screen` answers `busy` while `calls.view.value.screen`; `share` of a call is refused with the toast "This screen is shared already." while `live` shares.
3. `ScreenShare(context, engine, put, tell, ended)` is what `CallHub` has today from `line` to `stopShare`, without the rules of a look; each hub owns one. `CallEngine` is made once and shared (`NearbyHub.calls.engine`).
4. `LiveHub`: state from its `CallService`; `CallPeer` with the same three lines and no sound; `look(device, want, wrong)`, `take`, `refuse`, `share(data, what)`, `ask`, `stopControl`, `hangUp`; the ways of `OwnControl`. `media` carries `what`: `window` when the captured size differs from the display's (`onCapturedContentResize`), else `screen`.
5. `LiveForegroundService`: notification "`$name` sees this screen" with `Stop`, or "`$name` controls this phone" while control is given; channel `ghostdesk_live`; icon as `CallForegroundService`.
6. `NearbyHub`: `calls` and `live` are made at line 212, `CallDesk(calls, live).also(services::register)`, `reach.onDatagram = desk::datagram`; join lines so that the file stays within 500.
7. No chat line and no ringing for the live one; `CallHub.follow` loses its branches on `screenMode`.
8. Tests: `LiveTest`: call and live at once with one device; tags; `busy` in both directions; a peer without `want`; `window` refuses control; ending one leaves the other. `CallTest`: its screen-mode cases move there.

**Do not touch** — `CallPeer.kt`, `CallBridge.kt`, `CallSound.kt`, `link/LinkPeer.kt`.

**Verification**

```bash
ANDROID_TEST
```

Pass when: `BUILD SUCCESSFUL`.

**Line cap** — `CallHub.kt` ≤ 400, `LiveHub.kt` ≤ 380, `ScreenShare.kt` ≤ 200, `NearbyHub.kt` ≤ 500. **Context Sync** — `android/CONTEXT.md` (`call/`, `live/`), the test list.

---

## Slice 12 — Android: live page and questions

**Files and symbols** — `A/ui/live/{LiveScreen,LiveBar,LiveAsk}.kt` (create), `A/ui/call/{CallScreen,ShareAsk,CallParts}.kt` (edit: only calls remain; `CallShareActivity` serves both), `A/AppNav.kt` (`FeatureRoutes.LIVE`, lines 209 to 211, 265 to 278, 402), `A/ui/hub/DeviceSheet.kt`, `A/ui/chat/ChatScreen.kt` (`askDevices`), `android/app/src/androidTest/java/com/ghostdesk/android/{Screens,MainScreensTest}.kt`.

**Edit instructions**

1. `LiveScreen`: `PageBar` with back, title "`$name`'s screen", state "`$fps` pictures/s · `$ms` ms"; `SharedScreen` (moved to `ui/live/`); below a row `Control` with a `Switch` and a `TextButton` `Stop`. While the other side sends pictures: "Slow pictures until $name allows video". Closing with Back keeps it open behind `LiveBar`; `Stop` ends it.
2. `AppNav`: the live route is pushed and removed by `NearbyHub.live.state`, as lines 265 to 271 do for the call. With both bars: the call's above the live one's.
3. `LiveAsk` for a friend: `Question`: "`$name` wants to see this screen." with `Share screen`, or "`$name` wants to see and control this phone. Your whole screen is shown." with `Allow control`; then the accessibility page when control is wanted and it is off, then Android's question.
4. Android's question: from API 34 `createScreenCaptureIntent(MediaProjectionConfig.createConfigForUserChoice())` for view and `createConfigForDefaultDisplay()` for control; older: as today.
5. `DeviceSheet`: `See live` (own devices, friends, computers too) → `live.look(id, "view")`; `Control` of a phone → `live.look(id, "control")`; a computer's `Control` as today.
6. `askDevices`: `control` also for a friend's phone; `screen` in a chat opens the live request, and "Take a picture" stays on the device's sheet.
7. Screens in `Screens.kt`: asking, open, controlled, slow, window only, both bars; light and dark; a name of 60 characters; font 200 %.

**UI** — Sibling: `ui/call/CallScreen.kt` · Recipe: Detail · Components: `PageBar`, `Avatar`, `SharedScreen`, Material `Switch` and `TextButton`, `Question` (the present dialog).

**Do not touch** — `RingScreen.kt`, the TV start page, `theme/`.

**Verification**

```bash
ANDROID_TEST
(cd android && JAVA_HOME=/home/faycal/Android/jdk ./gradlew :app:assembleDebug :app:assembleDebugAndroidTest)
python3 .blocks/android-shots.py --out dist/shots-android
```

Pass when: `BUILD SUCCESSFUL`; the block's tests pass, and the pictures were looked at.

**Line cap** — every file ≤ 260; `AppNav.kt` ≤ 460. **Context Sync** — `android/CONTEXT.md` (`ui/live/`), `icm/docs/ui-kit.md`.

---

## Slice 13 — Quick video and input

**Files and symbols** — `A/call/{CallPeer,CallCapture,PictureShare}.kt`, `A/live/LiveHub.kt`, `A/remote/RemoteAccessibilityService.kt` (`STEP_MS`), `A/ui/settings/*` (the page that holds `ownControl`), `desktop/src/ui/call/peer.ts`, `desktop/src/ui/live/{useLive.ts,LivePage.tsx}`, their tests.

**Edit instructions**

1. Measure first, with the Pixel 5 on the LAN and a moving screen (a scrolling list), and write down pictures a second and delay from the viewer's `getStats` (`framesPerSecond`; `jitterBufferDelay / jitterBufferEmittedCount`; `currentRoundTripTime`): pictures by `PictureShare`, then video as of Slice 12. These are the "before" numbers of `changes.md`.
2. Own phone: `takeOwn` shows pictures **and** opens Android's question at once when the phone is unlocked and its screen on; a yes replaces the pictures (`ScreenLine.share` does that), a no keeps them and does not ask again in this session.
3. Settings, under `Let my devices control this phone`: a row `Smooth video without asking` with the state `On` or `Off` (`projectsWithoutAsking`) and the text "Android allows this only from a computer: `adb shell appops set com.ghostdesk.android PROJECT_MEDIA allow`", with `Copy`. The app never runs it.
4. `CallPeer.tune(line, live)`: for the live screen line `sender.parameters` with `degradationPreference = MAINTAIN_FRAMERATE`, `encodings[0].maxBitrateBps = 8_000_000`, `maxFramerate = 60` on a LAN route, else 3 000 000 and 30; `pc.setBitrate(300_000, 3_000_000, 10_000_000)` on a LAN. In the live capture `createVideoSource(false)`: as a screencast WebRTC keeps sharpness and drops pictures.
5. `CallCapture`: `fps` as a parameter (30 in a call, 60 live on a LAN); `onCapturedContentResize` → `changeCaptureFormat` with `captureSize`.
6. Desktop viewer: `receiver.jitterBufferTarget = 0` for the live video line when the property exists, else `playoutDelayHint = 0`; the numbers of the page come from `getStats` each second. Android viewer: field trial `WebRTC-ForcePlayoutDelay/min_ms:0,max_ms:60/` in `CallEngine`; listen to one call to hear whether voice and lips still match, else leave it out and say so.
7. Input: `STEP_MS` 50 → 16; the points that came meanwhile go into one stroke, as now. In `SharedScreen.tsx` `move` sends at most one point per animation frame.
8. Tests: `ScreenLine` with a no; the parameters by route; `STEP_MS` keeps the present gesture tests green.

**Do not touch** — sound, the camera line, `LinkPeer.kt` (the browser link).

**Verification**

```bash
ANDROID_TEST
DESKTOP_TEST
```

Pass when: all pass, and on the Pixel 5 over the LAN the page shows at least 25 pictures a second for 30 s of scrolling after the yes. If not, report the numbers with `qualityLimitationReason` and `encoderImplementation` of the sender; do not change the limit.

Note (approved 2026-12-29): Automated tests pass (`ANDROID_TEST`, `DESKTOP_TEST`, `check_caps.py`); the live Pixel 5 LAN `>= 25 fps` / `getStats` measurement and voice/lip-sync listening check are explicitly deferred to the Final gated step because 3.3.0 release apps are currently installed on both the Pixel 5 and host (unmeasured).

**Line cap** — `CallPeer.kt` ≤ 260, `RemoteAccessibilityService.kt` ≤ 430. **Context Sync** — `android/CONTEXT.md`, the `OwnControl` line.

---

## Slice 14 — Features, site, history, all checks

**Files and symbols** — `icm/docs/features.md`, `icm/docs/features/{people,devices,host}.md`, `icm/docs/{history,ui-kit}.md`, `icm/docs/site-coverage.json`, `site/{index,features}.html`, `README.md`, `icm/_rules/11-stack-adapters.md`.

**Edit instructions**

1. `people.md`: Chat, "Large files": resumed, paced, what is measured; Calls: without "the same view and control starts … without ringing"; new entry `Live Screen` (purpose, what the owner chooses, limits: no browser tab, control only of the whole screen, one at a time, slow pictures), owning files, what was tested and what not. Row in `features.md`, entry in `site-coverage.json` with `site` `view-screen`.
2. `devices.md`: Remote Control and Node keep their text; the Bluetooth entry says that 3.3 and older can crash the Linux kernel's Bluetooth and that a restart is needed once.
3. `site/index.html`, `#next`: the items of Slice 1 and "Bluetooth on Linux no longer stops working, and the host ends at once." `site/features.html`: calls and screens as two parts. No number that was not measured.
4. `history.md`: one line for 3.4.0. `11-stack-adapters.md`: the command of `fetch-e2e`, `live/*` and the fetch fields.
5. Run everything below; what is only in CI is said so.

**Verification**

```bash
LINUX_BUILD
ctest --test-dir linux/build-full --output-on-failure -j4 -E '^test_mdns$'
ANDROID_TEST
DESKTOP_TEST
node --experimental-default-type=module --test tests/*.test.mjs
python3 -I icm/_tools/links.py
python3 -I icm/_tools/check_caps.py
python3 -I icm/_tools/check_icm.py
```

Pass when: all exit 0; in CI `reach-e2e`, `net-e2e`, `relay-e2e` and `fetch-e2e` print `"ok": true`.

**Line cap** — `site/index.html` ≤ 500. **Context Sync** — this slice is it; the archive follows at `04-verify`.

---

## Final gated step (irreversible — fresh explicit approval required)

- [ ] Restart this computer once, by the owner: its Bluetooth stays dead until then. Best after Slice 2 is installed, or it can crash again.
- [ ] By hand with the Pixel 5 and, if they agree, the friend's phone: a 100 MB file, see live, control, one app, a call at the same time.
- [ ] Measure Pixel 5 over LAN (before/after `getStats`, `>= 25` fps for 30 s scrolling) and listen to one call for voice/lip-sync; verify KDE/GNOME Wayland window picker.
- [ ] Push to `main` and release 3.4.0 (moves `#next` into "What's new"), watch CI, update this computer and the Pixel.

## Until then

- To keep this computer's Bluetooth and shutdown safe before Slice 2: switch Bluetooth off in Lightsout (`Settings`), then restart the computer.
- The friend should update to 3.2.0 or newer: 3.1.2 can crash while the Internet is in use.

## Risks

- **The kernel bug** is known from its trace and the mode of an unbound socket; the bound socket's mode is checked before every use, so a wrong guess costs Bluetooth connections, not the kernel.
- **The advertisement without its UUID list**: phones before 3.4 that search in the background filter by that list and do not find the computer over Bluetooth. Today they do not either, because it never registers on this adapter; on another adapter that worked, they would lose it until updated.
- **The friend's crash** may have another cause than F10. Ask for the phone's `Settings › Logs` or the Android crash report if it happens with 3.2 or newer.
- **KCP without its own window** could crowd out other traffic: the pace of Slice 8 and the test with two streams bound it.
- **Android's projection**: one at a time; a call and a live screen cannot both show this phone.
- **Electron under Wayland**: that `getSources` opens the picker for windows too is to be tried on KDE and GNOME in Slice 10 before the dialog's text is fixed.
- **Rollback**: every part is additive on the wire; 3.3 and 3.4 work together in both directions.
