#!/usr/bin/env python3
"""
name: fetch-e2e
summary: Chat downloads between two built hosts on slowed links (tc netem): time, speed, restarts from zero, and how long a message takes meanwhile. Stories: lan, slow256k, slow128k, wan2m, wan8m, wan8mloss, cut (the link is down for 40 s in the middle), met (the sender reached the reader first), restart (the reader's host is stopped and started at 30 %), pause (from each side), send (`Send files` of three files between own devices: the link is down for 10 s, then the receiver is restarted), old (the holder is an older build).
params: --bin PATH (required; built with -DGHOSTDESK_TEST_HOOKS=ON), --stories a,b (default all), --old-bin PATH (a released headless binary built with test hooks, for `old`; skipped without it), --seconds N (default 110), --report (print numbers, judge nothing)
effects: read, exec; own user, network and mount namespaces and temporary folders; exits 77 when namespaces are not allowed
example: python3 .blocks/fetch-e2e.py --bin linux/build-hooks/ghostdesk-cli
"""
import argparse, hashlib, importlib.util, json, os, shutil, subprocess, sys, tempfile, threading, time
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
    "restart": ("lan", ["rate", "8mbit", "delay", "20ms"], 20, None, None),
    "pause": ("lan", ["rate", "8mbit", "delay", "20ms"], 20, None, None),
    "send": ("lan", ["rate", "8mbit", "delay", "20ms"], 20, None, None),
    "old": ("lan", ["rate", "8mbit", "delay", "20ms"], 8, None, None),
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


def fetch_of(hub, message): return next((f for f in hub.state()["services"]["chat"]["fetches"] if f["message"] == message), None)


def sha(path): return hashlib.sha256(path.read_bytes()).hexdigest()


def begin(name, net, world, folder):
    """A download of 20 MiB that has come to 30 %."""
    _, netem, mib, _, _ = STORIES[name]
    a, b, ends = pair(name, net, world)
    pc, far, file = net_e2e.hub(a), net_e2e.hub(b), folder / f"{name}.bin"
    file.write_bytes(os.urandom(1 << 20) * mib)
    to = pc.thread("bob")["id"]
    pc.post("chat/file", id=to, path=str(file), photo=False)
    offer = e2e.wait("the offer", lambda: far.file("alice", file.name), 40)
    for ns, dev in ends: net.run(ns, "tc", "qdisc", "add", "dev", dev, "root", "netem", *netem)
    thread, size = far.thread("alice")["id"], mib << 20
    far.post("chat/fetch", id=thread, message=offer["id"])
    e2e.wait("30 %", lambda: (fetch_of(far, offer["id"]) or {}).get("done", 0) > size * 0.3, 40)
    return a, b, pc, far, file, to, thread, offer["id"], size


def ended(b, far, file, message, seconds):
    e2e.wait("the end", lambda: fetch_of(far, message) is None and (b.down / file.name).exists(), seconds)
    e2e.need("the same bytes", sha(b.down / file.name) == sha(file))
    e2e.need("no part is left", not list(b.down.glob(".ghostdesk.part.*")))


def restart(name, net, world, folder):
    a, b, pc, far, file, to, thread, message, size = begin(name, net, world, folder)
    began, kept = time.monotonic(), fetch_of(far, message)["done"]
    b.stop()
    parts = list(b.down.glob(".ghostdesk.part.*")); e2e.need("the part is kept", len(parts) == 1 and parts[0].stat().st_size >= kept, parts)
    b.start()
    again = e2e.wait("the download is back", lambda: fetch_of(far, message), 20)
    e2e.need("from the bytes kept", again["done"] >= kept, (again, kept))
    ended(b, far, file, message, 60)
    return {"done_s": round(time.monotonic() - began, 1), "kept": kept, "again": again["done"]}


def pause(name, net, world, folder):
    a, b, pc, far, file, to, thread, message, size = begin(name, net, world, folder)
    began, out = time.monotonic(), {}

    def still(who, state):
        e2e.wait(f"paused by the {who}", lambda: (fetch_of(far, message)["state"], fetch_of(far, message)["by"]) == state, 10)
        time.sleep(1); at = fetch_of(far, message)["done"]; time.sleep(5)
        e2e.need(f"no byte while the {who} pauses", fetch_of(far, message)["done"] == at); out[who] = at
        return at

    far.post("chat/fetch-pause", id=thread, message=message)
    at = still("reader", ("paused", "me"))
    far.post("chat/fetch-go", id=thread, message=message)
    e2e.wait("it goes on", lambda: fetch_of(far, message)["done"] > at + (2 << 20), 20)
    pc.post("chat/send-pause", id=to, message=message)
    at = still("holder", ("paused", "them"))
    pc.post("chat/send-go", id=to, message=message)
    e2e.wait("the reader asks again by itself", lambda: (fetch_of(far, message) or {"done": size})["done"] > at, 70)
    ended(b, far, file, message, 40)
    return {"done_s": round(time.monotonic() - began, 1), **out}


def send(name, net, world, folder):
    a, b = world.home("alice"), world.home("bob")
    for host in (a, b): net_e2e.account(host, "alice"); host.stop()  # one person's two computers
    net.switch("s-party")
    for i, h in enumerate((a, b)): net.link(h.home.name, f"10.9.0.{i + 2}/24", "s-party", "lan1")
    a.start(); b.start()
    e2e.wait("paired", lambda: a.paired() and b.paired(), 40)
    files = [folder / f"part{i}.bin" for i in range(3)]
    for f in files: f.write_bytes(os.urandom(1 << 20) * 7)
    for h in (a, b): net.run(h.home.name, "tc", "qdisc", "add", "dev", "lan1", "root", "netem", *STORIES[name][1])
    began, most, cut, stopped = time.monotonic(), 0, False, False
    job = a.spawn("send", "--to", "bob", *files)
    try:
        while job.poll() is None and time.monotonic() - began < 100:
            now = next((t for t in b.state()["transfers"] if t["incoming"]), None)
            if now:
                e2e.need("no byte twice", now["done"] >= most, (now["done"], most)); most = now["done"]
            if not cut and most > 9 << 20:  # in the second file
                cut = True
                net.run("alice", "ip", "link", "set", "lan1", "down"); time.sleep(10); net.run("alice", "ip", "link", "set", "lan1", "up")
            elif cut and not stopped and most > 12 << 20:
                stopped = True; b.stop(); b.start()
            time.sleep(0.2)
        text = job.communicate(timeout=5)[0] if job.poll() is not None else ""
        e2e.need("sent", job.returncode == 0 and "Sent." in text and stopped, text)
    finally:
        if job.poll() is None: job.kill(); job.wait()
    for f in files: e2e.need("the same bytes", sha(b.down / f.name) == sha(f), f.name)
    e2e.need("nothing else is there", sorted(p.name for p in b.down.iterdir()) == [f.name for f in files], list(b.down.iterdir()))
    return {"done_s": round(time.monotonic() - began, 1)}


OWN = {"restart": restart, "pause": pause, "send": send}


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
        if name == "old" and not args.old_bin:
            results[name] = {"ok": True, "skipped": "needs --old-bin"}; return
        net, world = Net(name, args.bin, folder), None
        (folder / name).mkdir(); nets.append(net)
        try:
            world = net_e2e.World(net)
            if name == "old": world.old = {"alice": args.old_bin}
            if name in OWN:
                results[name] = {"ok": True, **OWN[name](name, net, world, folder / name)}; return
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
    p.add_argument("--bin", required=True); p.add_argument("--old-bin", default=""); p.add_argument("--stories", default=",".join(STORIES)); p.add_argument("--seconds", type=float, default=110)
    p.add_argument("--report", action="store_true"); p.add_argument("--inside", action="store_true", help=argparse.SUPPRESS)
    args = p.parse_args()
    args.bin = str(Path(args.bin).resolve())
    if args.old_bin: args.old_bin = str(Path(args.old_bin).resolve())
    if not Path(args.bin).is_file() or set(args.stories.split(",")) - set(STORIES):
        print(json.dumps({"error": "no such binary or story"})); return 2
    if args.inside: inside(args)
    space = ["unshare", "-nm"] if os.geteuid() == 0 else ["unshare", "-rnm"]
    try: allowed = subprocess.run([*space, "sh", "-c", "mount -t tmpfs tmpfs /run && ip netns add probe"], capture_output=True).returncode == 0
    except OSError: allowed = False
    if not allowed:
        print(json.dumps({"ok": False, "skipped": "namespaces are not allowed here"})); return 77
    again = [sys.executable, str(Path(__file__).resolve()), *sys.argv[1:], "--inside"]
    os.execvp(space[0], [*space, "sh", "-c", 'mount -t tmpfs tmpfs /run && exec "$@"', "sh", *again])


if __name__ == "__main__":
    sys.exit(main())
