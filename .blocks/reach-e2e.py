#!/usr/bin/env python3
"""
name: reach-e2e
summary: Run built hosts in isolated networks and check that they find and reach each other: two interfaces, no multicast, behind a second router (chat both ways and a file over the `reach` service), and a default route on the other interface.
params: --bin PATH (required; built with -DGHOSTDESK_TEST_HOOKS=ON), --jobs N (stories at once, default 4), --stories a,b (default all four; `one-net` is a control that any build passes), --fake-sysfs (for a build without the test hooks: show the test interfaces as hardware), --log-dir DIR (keep the hosts' logs)
effects: read, exec; own user, network and mount namespaces and temporary folders, away from the installed GhostDesk; exits 77 when namespaces are not allowed
example: python3 .blocks/reach-e2e.py --bin linux/build-hooks/ghostdesk-cli
"""
import argparse, hashlib, json, os, shutil, subprocess, sys, tempfile, threading, time
from pathlib import Path

import reach_net
import nearby_e2e_chat
from reach_net import e2e, Net

DEADLINE = 85  # seconds for all stories; the whole run ends within 90
MB = 2


def listed(host, *names, seconds=20):
    e2e.wait(f"{host.home.name} lists {', '.join(names)}", lambda: set(names) <= set(host.names()), seconds)


def one_net(net):
    """Control: one plain network."""
    s = net.switch("s1")
    net.link("one", "192.168.1.2/24", s); net.link("two", "192.168.1.3/24", s)
    a, b = net.host("one"), net.host("two")
    a.start(); b.start()
    listed(a, "two"); listed(b, "one")


def two_nets(net):
    s1, s2 = net.switch("s1"), net.switch("s2")
    net.link("middle", "192.168.1.2/24", s1); net.link("middle", "10.0.0.2/24", s2)
    net.link("first", "192.168.1.3/24", s1); net.link("second", "10.0.0.3/24", s2)
    middle, first, second = (net.host(n) for n in ("middle", "first", "second"))
    for h in (middle, first, second): h.start()
    listed(middle, "first", "second"); listed(first, "middle"); listed(second, "middle")


def no_multicast(net):
    s = net.switch("s1")
    net.link("one", "192.168.1.2/24", s); net.link("two", "192.168.1.3/24", s)
    for n in ("one", "two"): net.no_multicast(n)
    a, b = net.host("one"), net.host("two")
    a.start(); b.start()
    listed(a, "two"); listed(b, "one")


def two_routers(net):
    """inner -- router -- outer network -- the router above -- beyond"""
    inner, outer, beyond = net.switch("s-inner"), net.switch("s-outer"), net.switch("s-beyond")
    net.link("inner", "192.168.0.2/24", inner)
    net.link("router", "192.168.0.1/24", inner, "in0"); net.link("router", "192.168.1.2/24", outer, "out0")
    net.link("above", "192.168.1.1/24", outer, "in0"); net.link("above", "203.0.113.1/24", beyond, "out0")
    net.link("sink", "203.0.113.2/24", beyond, "in0")
    net.link("outer", "192.168.1.5/24", outer)
    net.route("inner", "192.168.0.1"); net.route("router", "192.168.1.1"); net.route("above", "203.0.113.2")
    net.route("outer", "192.168.1.1")
    net.nat("router", "out0"); net.forward("above")

    a, b = net.host("inner"), net.host("outer")
    t = time.monotonic()
    a.start(); b.start()
    left = lambda: max(0.1, 15 - (time.monotonic() - t))
    listed(a, "outer", seconds=left()); listed(b, "inner", seconds=left())
    # No packet of the outer host can reach the inner one: it goes through the connection that the inner one opened.
    via = next(d for d in b.state()["devices"] if d["name"] == "inner")["via"]
    e2e.need("the outer host's way", via == "reach", via)

    pc, far = nearby_e2e_chat.Hub(e2e, a), nearby_e2e_chat.Hub(e2e, b)
    friend = e2e.wait("chat sees outer", lambda: pc.device("outer"))
    pc.post("friend", id=friend["id"], op="ask")
    ask = e2e.wait("outer is asked", lambda: next((p for p in far.state()["prompts"] if p["service"] == "friend"), None))
    far.post("prompt", id=ask["id"], accept=True)
    e2e.wait("friends", lambda: (pc.device("outer") or {}).get("relation") == "friend")

    def heard(hub, name, text):
        def look():
            for p in hub.state()["prompts"]:
                if p["service"] == "chat": hub.post("prompt", id=p["id"], accept=True)
            return hub.said(name, text)
        e2e.wait(f"{hub.h.home.name} has {text!r}", look, 20)

    pc.post("chat/send", id=friend["id"], text="from inside")
    heard(far, "inner", "from inside")
    far.post("chat/send", id=e2e.wait("thread", lambda: far.thread("inner"))["id"], text="from outside")
    heard(pc, "outer", "from outside")

    file = net.folder / net.story / "from outer.bin"
    file.write_bytes(os.urandom(MB << 20))
    send = b.spawn("send", "--to", "inner", file)
    try:
        req = e2e.wait("file request", a.waiting)
        code, text = a.run("nearby", "accept", req["id"]); e2e.need("accept", code == 0, text)
        text = send.communicate(timeout=30)[0]; e2e.need("send", send.returncode == 0 and "Sent." in text, text)
    finally:
        if send.poll() is None: send.kill(); send.wait()
    digest = lambda path: hashlib.sha256(path.read_bytes()).digest()
    e2e.need("SHA-256", digest(a.down / file.name) == digest(file), file.name)


def hotspot(net):
    """The default route leaves through one interface; the friend is on the other."""
    home, own = net.switch("s-home"), net.switch("s-own")
    net.link("laptop", "192.168.1.2/24", home); net.link("laptop", "10.42.0.1/24", own)
    net.link("gateway", "192.168.1.1/24", home, "in0")
    net.link("friend", "10.42.0.2/24", own)
    net.route("laptop", "192.168.1.1"); net.route("friend", "10.42.0.1")
    a, b = net.host("laptop"), net.host("friend")
    a.start(); b.start()
    listed(a, "friend"); listed(b, "laptop")


STORIES = {"two-nets": two_nets, "no-multicast": no_multicast, "two-routers": two_routers, "hotspot": hotspot, "one-net": one_net}


def inside(args):
    if args.fake_sysfs:
        e2e.need("sysfs", subprocess.run(["mount", "-t", "tmpfs", "tmpfs", "/sys/class/net"]).returncode == 0)
        for i in range(4): Path(f"/sys/class/net/{reach_net.LAN}{i}/device").mkdir(parents=True)
    names, results, nets = args.stories.split(","), {}, []
    folder = Path(tempfile.mkdtemp(prefix="reach-e2e-"))
    slots = threading.Semaphore(max(1, args.jobs))

    def story(name):
        with slots:
            t = time.monotonic()
            # The story's name starts every one of its namespaces.
            net = Net(name, args.bin, folder)
            (folder / name).mkdir()
            nets.append(net)
            try:
                STORIES[name](net)
                out = {"ok": True}
            except Exception as error:
                out = {"ok": False, "why": str(error)[-300:]}
            out["seconds"] = round(time.monotonic() - t, 1)
            net.close()
            results.setdefault(name, out)

    threads = [threading.Thread(target=story, args=(n,), daemon=True) for n in names]
    for t in threads: t.start()
    end = time.monotonic() + DEADLINE
    for t in threads: t.join(max(0, end - time.monotonic()))
    for name in names: results.setdefault(name, {"ok": False, "seconds": DEADLINE, "why": "did not end in time"})
    for net in nets: net.close()
    if args.log_dir:
        for log in folder.glob("*/*/host.log"):
            Path(args.log_dir).mkdir(parents=True, exist_ok=True)
            shutil.copy(log, Path(args.log_dir) / f"{log.parts[-3]}-{log.parts[-2]}.log")
    ok = all(results[n]["ok"] for n in names)
    print(json.dumps({"ok": ok, "stories": {n: results[n] for n in names}}), flush=True)
    shutil.rmtree(folder, ignore_errors=True)
    os._exit(0 if ok else 1)  # a story that hangs must not hold the run


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--bin", required=True); p.add_argument("--jobs", type=int, default=4)
    p.add_argument("--stories", default="two-nets,no-multicast,two-routers,hotspot")
    p.add_argument("--fake-sysfs", action="store_true"); p.add_argument("--log-dir")
    p.add_argument("--inside", action="store_true", help=argparse.SUPPRESS)
    args = p.parse_args()
    args.bin = str(Path(args.bin).resolve())
    if not Path(args.bin).is_file() or set(args.stories.split(",")) - set(STORIES):
        print(json.dumps({"error": "no such binary or story"})); return 2
    if args.inside: inside(args)
    # Root (a CI runner) needs no user namespace.
    space = ["unshare", "-nm"] if os.geteuid() == 0 else ["unshare", "-rnm"]
    try:
        allowed = subprocess.run([*space, "sh", "-c", "mount -t tmpfs tmpfs /run && ip netns add probe"], capture_output=True).returncode == 0
    except OSError: allowed = False
    if not allowed:
        print(json.dumps({"ok": False, "skipped": "namespaces are not allowed here"})); return 77
    again = [sys.executable, str(Path(__file__).resolve()), *sys.argv[1:], "--inside"]
    os.execvp(space[0], [*space, "sh", "-c", 'mount -t tmpfs tmpfs /run && exec "$@"', "sh", *again])


if __name__ == "__main__":
    sys.exit(main())
