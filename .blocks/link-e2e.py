#!/usr/bin/env python3
"""
name: link-e2e
summary: Run built hosts behind symmetric NAT routers with lightsout-relay masters/relays and check strict (40 MiB, chat, folder, remote, call bridge, encrypted capture), blocked (UDP dropped one/both sides over TCP 443), lost (relay kill/failover/wait/resume), direct (upgrade to direct and fallback), and phone (--android RelayInteropTest.relay).
params: --bin PATH (required; -DGHOSTDESK_TEST_HOOKS=ON), --relay PATH (required; lightsout-relay), --stories a,b (default strict,blocked,lost,direct), --jobs N (default 4), --log-dir DIR, --no-proof (skip the proof that no direct meeting works; not for a pass), --android (needs JAVA_HOME)
effects: read, exec; own user, network and mount namespaces and temporary folders; nothing reaches the real Internet; exits 77 when namespaces are not allowed
example: python3 .blocks/link-e2e.py --bin linux/build-hooks/ghostdesk-cli --relay dist/relay/lightsout-relay
"""
import argparse, base64, hashlib, json, os, shutil, socket, struct, subprocess, sys, tempfile, threading, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import link_world as lw

e2e, Net, reach, hub, account, internet = lw.e2e, lw.Net, lw.reach, lw.hub, lw.account, lw.internet
LinkWorld, dir_state, wait_dir = lw.LinkWorld, lw.dir_state, lw.wait_dir
MASTERS, RELAYS, TLS_PORT, STUN_PORT = lw.MASTERS, lw.RELAYS, lw.TLS_PORT, lw.STUN_PORT
PROVE = "--no-proof" not in sys.argv
STORY_DEADLINE = int(os.environ.get("LINK_E2E_DEADLINE", "120"))


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while chunk := f.read(1 << 20):
            h.update(chunk)
    return h.digest()


def wait_way(host, peer_id, want, seconds=30):
    def look():
        links = lw.net_e2e.net_state(host).get("links") or []
        return any(l.get("id") == peer_id and l.get("way") in want for l in links)
    try: return e2e.wait(f"{host.home.name} way in {want}", look, seconds)
    except RuntimeError as error:
        st = lw.net_e2e.net_state(host)
        raise RuntimeError(f"{error}: {st.get('relay')} {st.get('links')} relays={len((st.get('directory') or {}).get('relays', []))} {current_way(host, peer_id)}")


def current_way(host, peer_id):
    links = lw.net_e2e.net_state(host).get("links") or []
    return next((l.get("way") for l in links if l.get("id") == peer_id), None)


def prove_no_direct(world, a, b):
    """Verify two symmetric-NAT friends cannot connect directly without any server."""
    empty = world.folder / "no-masters.json"
    empty.write_text('{"version":1,"updated_at":"2026-12-29","masters":[]}')
    old_m = a.env.get("GHOSTDESK_TEST_MASTERS")
    old_mb = b.env.get("GHOSTDESK_TEST_MASTERS")
    a.env["GHOSTDESK_TEST_MASTERS"] = str(empty)
    b.env["GHOSTDESK_TEST_MASTERS"] = str(empty)
    a.start(); b.start()
    internet(a, world); internet(b, world)
    lw.net_e2e.ready(a); lw.net_e2e.ready(b)
    pc = hub(a)
    e2e.need("alone", not any(d["online"] for d in pc.state()["devices"]), pc.state()["devices"])
    tid = e2e.wait("thread", lambda: pc.thread("bob"), 20)["id"]
    pc.post("call/start", contact=tid)
    done = e2e.wait("call ends noway", lambda: (lambda c: c if c["state"] == "idle" else None)(pc.state()["services"]["call"]), 25)
    e2e.need("symmetric NAT without server is noway", done["why"] == "noway", done)
    a.stop(); b.stop()
    if old_m is not None: a.env["GHOSTDESK_TEST_MASTERS"] = old_m
    if old_mb is not None: b.env["GHOSTDESK_TEST_MASTERS"] = old_mb


def setup_pair(world, a, b, prove=True, min_relays=1):
    account(a, "alice"); account(b, "bob"); a.stop(); b.stop()
    lw.net_e2e.friends_first(world, a, b)
    if prove and PROVE:
        prove_no_direct(world, a, b)
    a.start(); b.start()
    if world.port_443:
        hub(a).post("net/set", on=True, relays=[])
        hub(b).post("net/set", on=True, relays=[])
    else:
        internet(a, world); internet(b, world)
    wait_dir(a, "master-1", min_relays, seconds=45)
    wait_dir(b, "master-1", min_relays, seconds=45)
    return hub(a), hub(b)


def send_big_file(folder, sender, receiver, to_name, size_bytes, name="big.bin", timeout=60, on_wait=None):
    src = folder / name
    data = os.urandom(size_bytes)
    src.write_bytes(data)
    first_kib = data[:1024]
    send = sender.spawn("send", "--to", to_name, src)
    try:
        req = e2e.wait("file request", receiver.waiting, 35)
        code, text = receiver.run("nearby", "accept", req["id"])
        e2e.need("accept", code == 0, text)
        if on_wait:
            on_wait(send)
        out = send.communicate(timeout=timeout)[0]
        e2e.need("send", send.returncode == 0 and "Sent." in out, out)
    finally:
        if send.poll() is None:
            send.kill(); send.wait()
    e2e.need("SHA-256", sha256(receiver.down / name) == sha256(src), name)
    return first_kib


def run_chat(pc, far, text):
    tid = e2e.wait("thread", lambda: pc.thread("bob"), 20)["id"]
    pc.post("chat/send", id=tid, text=text)
    reach.heard(far, "alice", text, 30)
    e2e.wait("delivered", lambda: reach.state_of(pc, "bob", text) in (["delivered"], ["seen"]), 30)
    return tid


def run_folder(folder, pc, far, alice_id, bob_id):
    shared = folder / "shared"
    shared.mkdir(exist_ok=True)
    payload = os.urandom(256 << 10)
    (shared / "doc.bin").write_bytes(payload)
    far.post("folder/add", path=str(shared), name="Docs", level="read", devices=[alice_id])
    pc.post("folder/browse", device=bob_id)
    def wait_open():
        for p in far.state().get("prompts", []):
            if p.get("service") == "folder":
                far.post("prompt", id=p["id"], accept=True)
        v = pc.state()["services"]["folder"].get("visit")
        return v if v and v.get("state") == "open" and v.get("shares") else None
    visit = e2e.wait("share open", wait_open, 25)
    sid = visit["shares"][0]["id"]
    pc.post("folder/list", share=sid, path="")
    e2e.wait("doc listed", lambda: any(e["name"] == "doc.bin" for e in (pc.state()["services"]["folder"].get("visit") or {}).get("entries", [])), 20)
    pc.post("folder/get", share=sid, path="doc.bin")
    e2e.wait("doc downloaded", lambda: (pc.state()["services"]["folder"].get("transfer") or {}).get("state") == "done", 30)
    e2e.need("folder SHA-256", sha256(pc.h.down / "doc.bin") == hashlib.sha256(payload).digest(), "doc.bin")


def run_remote(pc, far, bob_id, packets=100):
    pc.post("remote/open", id=bob_id, use="remote")
    def wait_ctrl():
        st = far.state()
        for p in st.get("prompts", []):
            if p.get("service") == "remote":
                far.post("prompt", id=p["id"], accept=True)
        ctrls = st["services"]["remote"].get("controllers", [])
        if ctrls:
            return ctrls[0]
        sess = next((s for s in pc.state()["services"]["remote"].get("sessions", []) if s.get("id") == bob_id), {})
        if sess.get("state") == "closed":
            raise RuntimeError(f"remote closed: {sess}")
        return None
    ctrl = e2e.wait("remote controller", wait_ctrl, 25)
    # Use non-droppable button press/release pairs (0x12) so all packets arrive reliably.
    sent = 0
    while sent < packets:
        n = min(50, packets - sent)
        batch = [base64.b64encode(struct.pack(">BBB", 0x12, 0, (sent + i) % 2)).decode() for i in range(n)]
        pc.post("remote/events", id=bob_id, packets=batch)
        sent += n
    e2e.wait(f"remote {packets} packets", lambda: (next(iter(far.state()["services"]["remote"].get("controllers", [])), {})).get("rxPackets", 0) >= packets, 20)
    return ctrl["chId"]


def _bridge_addr(hub_obj):
    for sig in hub_obj.state()["services"]["call"].get("signals", []):
        c = (sig.get("ice") or {}).get("c", "")
        if c.startswith("candidate:lo 1 udp 1 "):
            parts = c.split()
            return parts[4], int(parts[5])
    return None


def _dgram_pump(ns_name, my_port_box, other_addr, count, got_box, barrier):
    with open(f"/run/netns/{ns_name}") as ns:
        os.setns(ns.fileno(), os.CLONE_NEWNET)
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        s.bind(("0.0.0.0", 0))
        my_port_box.append(s.getsockname()[1])
        # Send HI until both bridges open their R3 dgram stream (gd_call_bridge retries every 1s).
        s.sendto(b"HI", other_addr)
        barrier.wait(5)
        t_open = time.monotonic() + 0.6
        while time.monotonic() < t_open:
            s.sendto(b"HI", other_addr)
            time.sleep(0.1)
        sent = got = 0
        deadline = time.monotonic() + 15
        while (sent < count or got < count) and time.monotonic() < deadline:
            if sent < count:
                s.sendto(struct.pack(">I", sent) + b"x" * 24, other_addr)
                sent += 1
                s.settimeout(0)
                time.sleep(0.002)
            else:
                s.settimeout(0.05)
            try:
                while True:
                    if len(s.recv(2048)) == 28: got += 1
            except (BlockingIOError, socket.timeout):
                pass
        got_box.append(got)


def run_call_bridge(net, pc, far, tid, count=500):
    pc.post("call/start", contact=tid)
    e2e.wait("ringing in", lambda: far.state()["services"]["call"]["state"] == "ringing_in", 20)
    far.post("call/take")
    e2e.wait("call open", lambda: pc.state()["services"]["call"]["state"] == "open" and far.state()["services"]["call"]["state"] == "open", 20)
    addr_a = e2e.wait("bridge a", lambda: _bridge_addr(pc), 15)
    addr_b = e2e.wait("bridge b", lambda: _bridge_addr(far), 15)
    pa, pb, ga, gb, bar = [], [], [], [], threading.Barrier(2)
    ta = threading.Thread(target=_dgram_pump, args=(f"{net.story}-alice", pa, addr_a, count, ga, bar), daemon=True)
    tb = threading.Thread(target=_dgram_pump, args=(f"{net.story}-bob", pb, addr_b, count, gb, bar), daemon=True)
    ta.start(); tb.start()
    ta.join(25); tb.join(25)
    pc.post("call/end")
    e2e.wait("call idle", lambda: pc.state()["services"]["call"]["state"] == "idle", 10)
    e2e.need("bridge datagrams a", ga and ga[0] >= count, ga)
    e2e.need("bridge datagrams b", gb and gb[0] >= count, gb)


def s_strict(net, world):
    a, b = world.home("alice"), world.home("bob")
    pc, far = setup_pair(world, a, b, prove=True, min_relays=1)
    cap = world.capture("master1")
    before = world.iface_bytes("master1")
    try:
        secret_msg = f"secret-chat-{os.urandom(8).hex()}"
        tid = run_chat(pc, far, secret_msg)
        alice_id, bob_id = far.device("alice")["id"], pc.device("bob")["id"]
        wait_way(a, bob_id, ("relay",), 20)
        first_kib = send_big_file(world.folder, a, b, "bob", 40 << 20, "strict-40m.bin", timeout=45)
        run_folder(world.folder, pc, far, alice_id, bob_id)
        run_remote(pc, far, bob_id, 100)
        run_call_bridge(net, pc, far, tid, 500)
    finally:
        cap.stop()
    after = world.iface_bytes("master1")
    e2e.need("relay bytes grew", after > before + (40 << 20), (before, after))
    e2e.need("chat text not in relay dump", not cap.contains(secret_msg.encode()), cap.size())
    e2e.need("file first KiB not in relay dump", not cap.contains(first_kib), cap.size())


def s_blocked(net, world, stage=None):
    def mark(s):
        if stage is not None: stage[0] = s
    mark("home")
    a, b = world.home("alice"), world.home("bob")
    mark("setup")
    pc, far = setup_pair(world, a, b, prove=True, min_relays=1)
    # One side drops all UDP.
    mark("udp-block-alice")
    world.set_udp_block("alice", True)
    world.reset_proto_counters("alice")
    bob_id = e2e.wait("bob listed", lambda: pc.device("bob")["id"], 25)
    alice_id = e2e.wait("alice listed", lambda: far.device("alice")["id"], 25)
    mark("chat-one")
    tid = run_chat(pc, far, "blocked-one")
    mark("wait-relay443-alice")
    wait_way(a, bob_id, ("relay443",), 30)
    mark("file-one")
    send_big_file(world.folder, a, b, "bob", 10 << 20, "blocked-one.bin", timeout=45)
    c1 = world.proto_counters("alice")
    e2e.need("one-side tcp443 only", c1["tcp443"] > 0 and c1["tcpother"] == 0 and c1["udpout"] == 0, c1)
    # Both sides drop all UDP.
    mark("udp-block-bob")
    world.set_udp_block("bob", True)
    world.reset_proto_counters("bob")
    mark("chat-both")
    run_chat(pc, far, "blocked-both")
    mark("wait-relay443-bob")
    wait_way(b, alice_id, ("relay443",), 30)
    mark("file-both")
    send_big_file(world.folder, b, a, "alice", 10 << 20, "blocked-both.bin", timeout=45)
    mark("folder")
    run_folder(world.folder, pc, far, alice_id, bob_id)
    mark("remote")
    run_remote(pc, far, bob_id, 100)
    mark("call")
    run_call_bridge(net, pc, far, tid, 500)
    c2 = world.proto_counters("bob")
    e2e.need("both-side tcp443 only", c2["tcp443"] > 0 and c2["tcpother"] == 0 and c2["udpout"] == 0, c2)


def s_lost(net, world):
    a, b = world.home("alice"), world.home("bob")
    pc, far = setup_pair(world, a, b, prove=True, min_relays=2)
    bob_id = e2e.wait("bob listed", lambda: pc.device("bob")["id"], 25)
    run_chat(pc, far, "lost-start")
    wait_way(a, bob_id, ("relay",), 20)
    fsize = 40 << 20
    r1_tx0, r2_tx0 = world.iface_bytes("r1", direction="tx"), world.iface_bytes("r2", direction="tx")
    r1_txk = [r1_tx0]

    def kill_at_40(proc):
        base = world.iface_bytes("r1", direction="rx")
        e2e.wait("r1 reached 40%", lambda: world.iface_bytes("r1", direction="rx") - base >= int(fsize * 0.4), 30)
        t_kill, r2_base = time.monotonic(), world.iface_bytes("r2", direction="rx")
        r1_txk[0] = world.iface_bytes("r1", direction="tx")
        world.stop_relay("r1")
        e2e.wait("moved to r2", lambda: world.iface_bytes("r2", direction="rx") - r2_base > (1 << 20) or proc.poll() == 0, 15)
        gap = time.monotonic() - t_kill
        e2e.need("failover gap <= 10s", gap <= 10.0, (round(gap, 2), world.iface_bytes("r2", direction="rx") - r2_base, lw.net_e2e.net_state(a).get("relay"), lw.net_e2e.net_state(a).get("links")))

    send_big_file(world.folder, a, b, "bob", fsize, "lost-1.bin", timeout=50, on_wait=kill_at_40)
    # Forwarded bytes across both relays (TX before kill on r1 + TX on r2).
    total_tx = (r1_txk[0] - r1_tx0) + (world.iface_bytes("r2", direction="tx") - r2_tx0)
    e2e.need("no excessive resend", total_tx < int(fsize * 1.5), total_tx)

    # Now kill the last relay too mid-file; file waits, relay comes back, resumes.
    fsize2 = 20 << 20

    def kill_last_and_restore(proc):
        base2 = world.iface_bytes("r2", direction="rx")
        e2e.wait("r2 started file2", lambda: world.iface_bytes("r2", direction="rx") - base2 >= (3 << 20), 25)
        world.stop_relay("r2")
        time.sleep(5)
        e2e.need("file still waiting with no relay", proc.poll() is None, proc.returncode)
        world.start_relay(*RELAYS[0][:3])

    send_big_file(world.folder, a, b, "bob", fsize2, "lost-2.bin", timeout=50, on_wait=kill_last_and_restore)


def s_direct(net, world):
    a, b = world.home("alice"), world.home("bob")
    pc, far = setup_pair(world, a, b, prove=True, min_relays=1)
    alice_id = e2e.wait("alice listed", lambda: far.device("alice")["id"], 25)
    bob_id = e2e.wait("bob listed", lambda: pc.device("bob")["id"], 25)
    run_chat(pc, far, "direct-start")
    wait_way(a, bob_id, ("relay",), 20)
    ch_before = run_remote(pc, far, bob_id, 10)
    shared = world.folder / "dshare"
    shared.mkdir(exist_ok=True)
    big = os.urandom(30 << 20)
    (shared / "stream.bin").write_bytes(big)
    far.post("folder/add", path=str(shared), name="D", level="read", devices=[alice_id])
    pc.post("folder/browse", device=bob_id)
    visit = e2e.wait("share open", lambda: (lambda v: v if v and v.get("state") == "open" and v.get("shares") else None)(pc.state()["services"]["folder"].get("visit")), 20)
    pc.post("folder/get", share=visit["shares"][0]["id"], path="stream.bin")
    e2e.wait("transfer running", lambda: (pc.state()["services"]["folder"].get("transfer") or {}).get("done", 0) > (1 << 20), 20)

    # Switch routers to ordinary NAT (nft replace).
    world.set_router_symmetric("alice", False)
    world.set_router_symmetric("bob", False)
    wait_way(a, bob_id, ("direct",), 100)
    wait_way(b, alice_id, ("direct",), 30)
    time.sleep(0.5)
    r_before = world.iface_bytes("master1")
    time.sleep(2)
    r_after = world.iface_bytes("master1")
    e2e.need("relay bytes stand still on direct", r_after - r_before < 65536, (r_before, r_after))
    e2e.wait("stream.bin done", lambda: (pc.state()["services"]["folder"].get("transfer") or {}).get("state") == "done", 35)
    e2e.need("stream SHA-256", sha256(a.down / "stream.bin") == hashlib.sha256(big).digest())
    ctrl = next(iter(far.state()["services"]["remote"].get("controllers", [])), {})
    e2e.need("same remote channel chId", ctrl.get("chId") == ch_before, (ch_before, ctrl))

    # Strict again, and the direct way is cut; other connections live on: back on relay within 10 s.
    world.set_router_symmetric("alice", True, forget=False)
    world.set_router_symmetric("bob", True, forget=False)
    world.set_direct_cut("alice", world.router_ips["bob"], True)
    world.set_direct_cut("bob", world.router_ips["alice"], True)
    run_remote(pc, far, bob_id, 5)
    wait_way(a, bob_id, ("relay", "relay443"), 10)


STORIES = {
    "strict": (s_strict, dict(relays=False)),
    "blocked": (s_blocked, dict(relays=False, port_443=True)),
    "lost": (s_lost, dict(relays=True, relay_subset=RELAYS[:2], own_relay=False, public_url=False)),
    "direct": (s_direct, dict(relays=False)),
}


def inside(args):
    names = ["phone"] if args.android else args.stories.split(",")
    results, nets = {}, []
    folder = Path(tempfile.mkdtemp(prefix="link-e2e-"))
    slots = threading.Semaphore(max(1, args.jobs))

    def story(name):
        with slots:
            t = time.monotonic()
            net, world, err = Net(name, args.bin, folder), None, []
            (folder / name).mkdir()
            nets.append(net)
            stage = ["init"]
            try:
                if name == "phone":
                    world = LinkWorld(net, args.relay, relays=False)
                    fn = lambda n, w: lw.android_story(args, n, w)
                else:
                    fn, kw = STORIES[name]
                    world = LinkWorld(net, args.relay, **kw)
                w = threading.Thread(target=lambda: _run_story(fn, net, world, err, stage), daemon=True)
                w.start(); w.join(STORY_DEADLINE)
                out = {"ok": False, "why": f"did not end in time (at {stage[0]})"} if w.is_alive() else ({"ok": False, "why": str(err[0])[-300:]} if err else {"ok": True})
            except Exception as exc:
                out = {"ok": False, "why": str(exc)[-300:]}
            out["seconds"] = round(time.monotonic() - t, 1)
            net.close()
            if world: world.close()
            results[name] = out

    threads = [threading.Thread(target=story, args=(n,)) for n in names]
    for th in threads: th.start()
    for th in threads: th.join()
    for net in nets: net.close()
    if args.log_dir:
        Path(args.log_dir).mkdir(parents=True, exist_ok=True)
        for log in folder.rglob("*.log"):
            shutil.copy(log, Path(args.log_dir) / "-".join(log.relative_to(folder).parts))
    ok = all(results[n]["ok"] for n in names)
    print(json.dumps({"ok": ok, "stories": {n: results[n] for n in names}}), flush=True)
    shutil.rmtree(folder, ignore_errors=True)
    os._exit(0 if ok else 1)


def _run_story(fn, net, world, err, stage=None):
    try:
        try:
            fn(net, world, stage=stage)
        except TypeError:
            fn(net, world)
    except Exception as exc: err.append(exc)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--bin", required=True); p.add_argument("--relay", required=True)
    p.add_argument("--stories", default=",".join(STORIES)); p.add_argument("--log-dir")
    p.add_argument("--jobs", type=int, default=4); p.add_argument("--android", action="store_true")
    p.add_argument("--no-proof", action="store_true", help="skip the run without a server; for repeated runs while working")
    p.add_argument("--inside", action="store_true", help=argparse.SUPPRESS)
    p.add_argument("--classpath", help=argparse.SUPPRESS); p.add_argument("--lib", help=argparse.SUPPRESS)
    args = p.parse_args()
    args.bin, args.relay = str(Path(args.bin).resolve()), str(Path(args.relay).resolve())
    if not Path(args.bin).is_file() or not Path(args.relay).is_file() or (not args.android and set(args.stories.split(",")) - set(STORIES)):
        print(json.dumps({"error": "no such binary, relay or story"})); return 2
    if args.inside: inside(args)
    space = ["unshare", "-nm"] if os.geteuid() == 0 else ["unshare", "-rnm"]
    try:
        allowed = subprocess.run([*space, "sh", "-c", "mount -t tmpfs tmpfs /run && ip netns add probe"], capture_output=True).returncode == 0
    except OSError: allowed = False
    if not allowed:
        print(json.dumps({"ok": False, "skipped": "namespaces are not allowed here"})); return 77
    again = [sys.executable, str(Path(__file__).resolve()), *sys.argv[1:], "--inside"]
    if args.android:
        lib = HERE.parent / "android/app/build/lo-host"
        try:
            subprocess.run(["cmake", "-S", str(HERE.parent / "android/app/src/main/cpp"), "-B", str(lib)], check=True, capture_output=True)
            subprocess.run(["cmake", "--build", str(lib), "-j8"], check=True, capture_output=True)
            again += ["--lib", str(lib), "--classpath", e2e.build_android()]
        except (OSError, subprocess.CalledProcessError, RuntimeError) as error:
            print(json.dumps({"error": "the Android code does not build: " + str(error)[-300:]})); return 1
    os.execvp(space[0], [*space, "sh", "-c", 'mount -t tmpfs tmpfs /run && exec "$@"', "sh", *again])


if __name__ == "__main__":
    sys.exit(main())
