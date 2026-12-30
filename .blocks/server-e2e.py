#!/usr/bin/env python3
"""
name: server-e2e
summary: Run lightsout-relay servers with their own rules in isolated namespaces and check stranger (who is let in, forged, expired and withdrawn TURN credentials, an invitation, an empty tunnel), limits (8 allocations, speed, end of the month), private (no packet to a private neighbour, a low port or the metadata address), old (3.4.0 hosts and a 0.2.0 server), and quiet (logs without address, id or name).
params: --bin PATH (required; -DGHOSTDESK_TEST_HOOKS=ON), --relay PATH (required; lightsout-relay), --old-bin PATH and --old-relay PATH (3.4.0 built with test hooks, and its lightsout-relay; without them `old` is skipped, which is not a pass), --stories a,b (default all), --jobs N (default 4), --log-dir DIR
effects: read, exec; own user, network and mount namespaces and temporary folders; nothing reaches the real Internet; exits 77 when namespaces are not allowed
example: python3 .blocks/server-e2e.py --bin linux/build-hooks/ghostdesk-cli --relay dist/relay/lightsout-relay --old-bin old/ghostdesk-cli --old-relay old/lightsout-relay
"""
import argparse, base64, hashlib, hmac, importlib.util, json, os, re, shutil, socket, ssl, struct, subprocess, sys, tempfile, threading, time
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import link_world as lw
_spec = importlib.util.spec_from_file_location("link_e2e", HERE / "link-e2e.py")
le = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(le)

e2e, Net, reach, hub, account, internet = lw.e2e, lw.Net, lw.reach, lw.hub, lw.account, lw.internet
relay_e2e, net_e2e, LinkWorld, wait_dir = lw.relay_e2e, lw.net_e2e, lw.LinkWorld, lw.wait_dir
MASTERS, TLS_PORT, STUN_PORT = lw.MASTERS, lw.TLS_PORT, lw.STUN_PORT
M1, M2 = MASTERS[0][2], MASTERS[1][2]
CODE, SECRET, DEADLINE = "e2e-setup-code-0123", "e2e-turn-secret", 120
attr, attrs_of, xor_addr = relay_e2e.stun_attr, relay_e2e.stun_attrs, relay_e2e.xor_addr


def in_ns(net, ns, fn):
    """What `fn` opens belongs to the namespace, also afterwards."""
    out = []

    def run():
        with open(f"/run/netns/{net.story}-{ns}") as f: os.setns(f.fileno(), os.CLONE_NEWNET)
        try: out.append((fn(), None))
        except Exception as error: out.append((None, error))
    t = threading.Thread(target=run); t.start(); t.join()
    if out[0][1]: raise out[0][1]
    return out[0][0]


class Person:
    """A device of its own that speaks the protocol of the server by hand."""

    def __init__(self, net, ns, world):
        self.net, self.ns, self.world, self.key = net, ns, world, ec.generate_private_key(ec.SECP256R1())
        self.pub = self.key.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
        self.id = hashlib.sha256(relay_e2e.SPKI_P256_PREFIX + self.pub).hexdigest()[:32]

    def open(self, ip, path="/ws"):
        def go():
            ctx = ssl.create_default_context(cafile=str(self.world.ca))
            s = ctx.wrap_socket(socket.create_connection((ip, TLS_PORT), timeout=10), server_hostname=ip)
            s.sendall(f"GET {path} HTTP/1.1\r\nHost: {ip}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: {base64.b64encode(os.urandom(16)).decode()}\r\nSec-WebSocket-Version: 13\r\n\r\n".encode())
            head = b""
            while b"\r\n\r\n" not in head: head += s.recv(1)
            e2e.need("upgrade", b" 101 " in head, head)
            return s
        self.sock = in_ns(self.net, self.ns, go)
        return self

    def say(self, **msg):
        data, mask = json.dumps(msg).encode(), os.urandom(4)
        head = bytes([0x81, 0x80 | len(data)]) if len(data) < 126 else b"\x81\xfe" + struct.pack(">H", len(data))
        self.sock.sendall(head + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

    def _take(self, n):
        out = b""
        while len(out) < n:
            part = self.sock.recv(n - len(out))
            if not part: raise EOFError
            out += part
        return out

    def hear(self, *kinds, seconds=8):
        """The next message of one of these types; None when the server ended the connection, False when it says nothing."""
        end = time.monotonic() + seconds
        while True:
            self.sock.settimeout(max(0.05, end - time.monotonic()))
            try:
                op, n = self._take(2)
                n &= 127
                if n > 125: n = int.from_bytes(self._take(2 if n == 126 else 8), "big")
                data = self._take(n)
            except TimeoutError: return False
            except (EOFError, ConnectionError, ssl.SSLError): return None
            if op & 15 == 8: return None
            if op & 15 != 1: continue
            msg = json.loads(data)
            if not kinds or msg.get("type") in kinds: return msg

    def enter(self, ip, master, code=None):
        self.open(ip).say(type="hello", v=1)
        sig = self.key.sign(f"lightsout-master-v1\n{master}\n{self.hear('nonce')['nonce']}".encode(), ec.ECDSA(hashes.SHA256()))
        self.say(type="prove", device=self.id, key=base64.b64encode(self.pub).decode(), sig=base64.b64encode(sig).decode())
        if code: self.say(type="enter", code=code)
        return self.hear("welcome", "error")

    def turn(self, master):
        self.say(type="turn", node_id=master)
        t = self.hear("turn", "error")
        e2e.need("credentials", t and t["type"] == "turn", t)
        return t["username"], t["credential"]


class Turn:
    def __init__(self, net, ns, ip, user, cred):
        self.to, self.user, self.cred, self.auth = (ip, STUN_PORT), user, cred, None
        self.s = in_ns(net, ns, lambda: socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
        self.s.settimeout(3)

    def ask(self, kind, *items):
        """0, or the error code; the attributes are in `last`."""
        for _ in range(2):
            body = b"".join(items)
            if self.auth:
                realm, nonce = self.auth
                body += attr(6, self.user.encode()) + attr(0x14, realm) + attr(0x15, nonce)
                head = struct.pack(">HH", kind, len(body) + 24) + relay_e2e.COOKIE + os.urandom(12) + body
                key = hashlib.md5(b":".join((self.user.encode(), realm, self.cred.encode()))).digest()
                msg = head + attr(8, hmac.new(key, head, hashlib.sha1).digest())
            else: msg = struct.pack(">HH", kind, len(body)) + relay_e2e.COOKIE + os.urandom(12) + body
            self.s.sendto(msg, self.to)
            got, self.last = attrs_of(self.s.recv(4096))
            if got & 0x110 != 0x110: return 0
            code, fresh = self.last[9][2] * 100 + self.last[9][3], not self.auth
            if code in (401, 438) and 0x15 in self.last: self.auth = (self.last[0x14], self.last[0x15])
            if not (fresh and code == 401): return code
        return code

    def allocate(self): return self.ask(3, attr(0x19, b"\x11\0\0\0"))
    def permit(self, ip): return self.ask(8, attr(0x12, xor_addr(ip, 0)))
    def channel(self, ip, port): return self.ask(9, attr(0x0C, b"\x40\x01\0\0"), attr(0x12, xor_addr(ip, port)))

    def send(self, ip, port, data):
        body = attr(0x12, xor_addr(ip, port)) + attr(0x13, data)
        self.s.sendto(struct.pack(">HH", 0x16, len(body)) + relay_e2e.COOKIE + os.urandom(12) + body, self.to)


def own_password(user, secret=SECRET): return base64.b64encode(hmac.new(secret.encode(), user.encode(), hashlib.sha1).digest()).decode()


def pair_on_server(world):
    """alice owns the first server and bob is her friend; neither knows another one."""
    a, b = world.home("alice"), world.home("bob")
    account(a, "alice"); account(b, "bob"); a.stop(); b.stop()
    net_e2e.friends_first(world, a, b)
    empty = world.folder / "none.json"
    empty.write_text('{"version":1,"updated_at":"2026-12-29","masters":[]}')
    link = f"lightsout://server?v=1&u=wss%3A%2F%2F{M1}%2Fws"
    for h, tail in ((a, f"&c={CODE}"), (b, "")):
        h.env["GHOSTDESK_TEST_MASTERS"] = str(empty)
        h.start(); internet(h, world)
        hub(h).post("net/server-add", link=link + tail)
        mine = lambda: (net_e2e.net_state(h).get("servers") or [{}])[0]
        try: e2e.wait(f"{h.home.name} is let in", lambda: mine().get("state") == "up", 20)
        except Exception as error: raise RuntimeError(f"{error}: {mine()} {lw.dir_state(h)}")
        if h is a: e2e.wait("bob is on the list", lambda: (relay_e2e.hub_raw(a, "net/server-people", id=mine()["id"])[1] or {}).get("friends"), 25)
    return a, b, hub(a), hub(b)


def s_stranger(net, world):
    a, b, pc, far = pair_on_server(world)
    roles = [net_e2e.net_state(h)["servers"][0]["role"] for h in (a, b)]
    e2e.need("roles", roles == ["owner", "friend"], roles)
    le.run_chat(pc, far, "before-the-stranger")
    x = Person(net, "fakes", world)
    said = x.enter(M1, "master-1")
    e2e.need("a stranger is told so", said and said.get("error") == "not allowed" and x.hear() is None, said)
    # Every kind of message without being let in: no answer but an error.
    for msg in (dict(type="directory"), dict(type="turn", node_id="master-1"), dict(type="people"), dict(type="invite", uses=1, days=1),
                dict(type="people_set", own=[x.id], friends=[]), dict(type="remove", device=far.device("alice")["id"]), dict(type="listen", keys=["0" * 64]),
                dict(type="post", to="0" * 64, data="AAAA"), dict(type="job_get", job="0" * 64), dict(type="selftest", id="1", endpoints=[]),
                dict(type="probe", node_id="master-1", n=1), dict(type="uninvite", code="x"), dict(type="speed", id="1")):
        x.open(M1).say(**msg)
        got = x.hear(seconds=1.5)
        e2e.need(f"{msg['type']} refused", not got or got["type"] == "error", got)
    # Credentials: made up, over, and with the wrong secret. The second server has an owner of its own here.
    now = int(time.time())
    for name, user, cred in (("made up", f"{now + 900}:{x.id[:16]}", "guess"), ("other secret", f"{now + 900}:{x.id[:16]}", own_password(f"{now + 900}:{x.id[:16]}", "no")),
                             ("over", f"{now - 5}:{x.id[:16]}", own_password(f"{now - 5}:{x.id[:16]}"))):
        code = Turn(net, "fakes", M1, user, cred).allocate()
        e2e.need(f"credential {name}", code in (401, 403), code)
    owner, friend, guest = (Person(net, "fakes", world) for _ in range(3))
    e2e.need("owner", owner.enter(M2, "master-2", CODE).get("role") == "owner")
    e2e.need("the code works once", guest.enter(M2, "master-2", CODE).get("error") == "not allowed")
    owner.say(type="people_set", own=[], friends=[friend.id]); time.sleep(0.5)
    e2e.need("friend", friend.enter(M2, "master-2").get("role") == "friend")
    user, cred = friend.turn("master-2")
    held = Turn(net, "fakes", M2, user, cred)
    e2e.need("a friend's allocation", held.allocate() == 0)
    owner.say(type="people_set", own=[], friends=[])
    e2e.need("thrown out", friend.hear("none", seconds=6) is None)
    time.sleep(5)
    e2e.need("its allocation ended", held.ask(4, attr(0x0D, struct.pack(">I", 600))) != 0)
    code = Turn(net, "fakes", M2, user, cred).allocate()
    e2e.need("withdrawn credential", code == 403, code)
    owner.say(type="invite", uses=1, days=1)
    code = owner.hear("invite")["code"]
    e2e.need("invited", guest.enter(M2, "master-2", code).get("role") == "guest")
    e2e.need("once only", x.enter(M2, "master-2", code).get("error") == "not allowed")
    # A tunnel that shows no credential ends by itself.
    x.open(M1, "/relay")
    t = time.monotonic()
    e2e.need("empty tunnel ends", x.hear(seconds=15) is None and time.monotonic() - t < 14, time.monotonic() - t)
    # A whole host that is not let in still has Nostr, and the others go on.
    c = world.home("carol")
    account(c, "carol"); internet(c, world)
    e2e.wait("carol is connected", lambda: net_e2e.net_state(c)["state"] == "ready", 30)
    e2e.need("carol is online without a server", lw.dir_state(c).get("state") != "ready", net_e2e.net_state(c))
    le.run_chat(pc, far, "after-the-stranger")


def s_limits(net, world):
    now = time.gmtime()
    a, b, pc, far = pair_on_server(world)
    # alice's month has 20 MiB left: the file is read when the server starts.
    world.stop_master("master1")
    (world.caches["master1"] / "usage.json").write_text(json.dumps(
        {"v": 1, "month": time.strftime("%Y-%m", now), "marks": {far.device("alice")["id"][:16]: 1_000_000_000 - (20 << 20)}, "before": {}}))
    world.start_master(*MASTERS[0])
    # By hand on the second server, 8 Mbit/s for a device: allocations and speed.
    one, two = Person(net, "fakes", world), Person(net, "fakes", world)
    one.enter(M2, "master-2", CODE)
    one.say(type="people_set", own=[two.id], friends=[]); time.sleep(0.5)
    two.enter(M2, "master-2")
    who = one.turn("master-2")
    many = [Turn(net, "fakes", M2, *who) for _ in range(9)]
    codes = [t.allocate() for t in many]
    e2e.need("8 and no ninth", codes == [0] * 8 + [486], codes)
    other = Turn(net, "fakes", M2, *two.turn("master-2"))
    e2e.need("another device has its own", other.allocate() == 0)
    sinks = [in_ns(net, "fakes", lambda: socket.socket(socket.AF_INET, socket.SOCK_DGRAM)) for _ in range(2)]
    got, stop = [[], []], threading.Event()
    for s in sinks: s.bind((net_e2e.FAKES, 0)); s.settimeout(0.3); s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 4 << 20)

    def drain(i):
        while not stop.is_set():
            try: got[i].append((time.monotonic(), len(sinks[i].recv(2048))))
            except socket.timeout: pass

    def flood(turn, port, mbit):
        chunk, gap, at = os.urandom(1000), 8000 / (mbit * 1e6), time.monotonic()
        while not stop.is_set():
            turn.send(net_e2e.FAKES, port, chunk); at += gap
            time.sleep(max(0, at - time.monotonic()))
    for t in (many[0], other): e2e.need("permission", t.permit(net_e2e.FAKES) == 0)
    work = [threading.Thread(target=drain, args=(i,)) for i in (0, 1)]
    work += [threading.Thread(target=flood, args=(t, s.getsockname()[1], m)) for t, s, m in ((many[0], sinks[0], 24), (other, sinks[1], 2))]
    begun = time.monotonic()
    for w in work: w.start()
    time.sleep(9); stop.set()
    for w in work: w.join()
    rates = [sum(n for t, n in g if 3 <= t - begun < 8) * 8 / 5e6 for g in got]
    e2e.need("speed of the setting", 7.2 <= rates[0] <= 8.8, rates)
    e2e.need("the second is not slowed", 1.8 <= rates[1] <= 2.2, rates)
    # The month of alice ends in the middle of a file; messages go on.
    e2e.wait("alice is back", lambda: lw.dir_state(a).get("state") == "ready", 60)
    le.run_chat(pc, far, "month-start")
    src = world.folder / "month.bin"
    src.write_bytes(os.urandom(40 << 20))
    send = a.spawn("send", "--to", "bob", src)
    try:
        b.run("nearby", "accept", e2e.wait("request", b.waiting, 35)["id"])
        r = e2e.wait("the month is over", lambda: (lambda r: r if r["why"] == "month" else None)(net_e2e.net_state(a)["relay"]), 45)
        e2e.need("till when", r["state"] == "refused" and r["till"] > time.time(), r)
    finally: send.kill(); send.wait()
    tid = pc.thread("bob")["id"]
    pc.post("chat/send", id=tid, text="month-over")
    reach.heard(far, "alice", "month-over", 45)


def s_private(net, world):
    net.link("neighbour", "10.77.0.2/24", net.switch("dc"), "eth0")
    net.link("master1", "10.77.0.1/24", "dc", "dc0")
    net.run("master1", "ip", "addr", "add", "169.254.169.254/32", "dev", "dc0")
    rule = "table ip seen {\n chain in {\n  type filter hook input priority 0;\n  meta l4proto udp %s counter\n }\n}\n"
    net.run("neighbour", "nft", "-f", "-", typed=rule % "")
    net.run("master1", "nft", "-f", "-", typed=rule % "udp dport { 22, 9999 }")
    who = Person(net, "fakes", world)
    e2e.need("owner", who.enter(M1, "master-1", CODE).get("role") == "owner")
    t = Turn(net, "fakes", M1, *who.turn("master-1"))
    e2e.need("allocation", t.allocate() == 0)
    t.permit(M1)
    for ip, port in (("10.77.0.2", 9999), ("169.254.169.254", 9999), ("127.0.0.1", 9999), (M1, 22)):
        if ip != M1: e2e.need(f"permission for {ip}", t.permit(ip) == 403, t.last)
        e2e.need(f"channel to {ip}:{port}", t.channel(ip, port) == 403, t.last)
        for _ in range(20): t.send(ip, port, b"knock")
    time.sleep(1)
    for ns in ("neighbour", "master1"):
        n = int(net.run(ns, "nft", "list", "chain", "ip", "seen", "in").split("counter packets ")[1].split()[0])
        e2e.need(f"no packet at {ns}", n == 0, n)


def s_old(net, world):
    """alice is new, bob and dave are 3.4.0; the first server is 0.3.0, the second 0.2.0."""
    new, old = world.home("alice"), world.home("bob")
    old.bin = net.old_bin
    pc, far = le.setup_pair(world, new, old, prove=False)
    bob = e2e.wait("bob listed", lambda: pc.device("bob")["id"], 40)
    le.run_chat(pc, far, "new-to-old")
    le.wait_way(new, bob, ("relay",), 20)
    le.send_big_file(world.folder, new, old, "bob", 5 << 20, "to-old.bin", timeout=30)
    le.send_big_file(world.folder, old, new, "alice", 5 << 20, "to-new.bin", timeout=30)


def s_old_two(net, world):
    """Two of 3.4.0 on a 0.3.0 server: the list of relays, and the mailbox while one is away."""
    a, b = world.home("alice"), world.home("bob")
    a.bin = b.bin = net.old_bin
    account(a, "alice"); account(b, "bob"); a.stop(); b.stop()
    net_e2e.friends_first(world, a, b)
    a.start(); internet(a, world); wait_dir(a, "master-1", 1, seconds=45)
    relay_e2e.wait_caches(a, 1, 45)
    pc = hub(a)
    pc.post("chat/send", id=e2e.wait("thread", lambda: pc.thread("bob"))["id"], text="kept-for-you")
    e2e.wait("kept", lambda: world.all_cache_counts()["master1"] == 1, 30)
    a.stop(); b.start(); internet(b, world); wait_dir(b, "master-1", seconds=45)
    reach.heard(hub(b), "alice", "kept-for-you", 45)


def s_old_server(net, world):
    """Two new ones on a 0.2.0 server: the relay over UDP."""
    a, b = world.home("alice"), world.home("bob")
    pc, far = le.setup_pair(world, a, b, prove=False)
    bob = e2e.wait("bob listed", lambda: pc.device("bob")["id"], 40)
    le.run_chat(pc, far, "on-an-old-server")
    le.wait_way(a, bob, ("relay",), 20)
    le.send_big_file(world.folder, a, b, "bob", 5 << 20, "old-server.bin", timeout=30)


OWN = dict(relays=False, access="owner")
STORIES = {
    "stranger": (s_stranger, dict(**OWN, master_env={"SETUP_CODE": CODE, "TURN_SECRET": SECRET})),
    "limits": (s_limits, dict(**OWN, master_env={"SETUP_CODE": CODE, "DEVICE_MBIT": "8", "DEVICE_MONTH_GB": "1"})),
    "private": (s_private, dict(**OWN, master_env={"SETUP_CODE": CODE, "ALLOW_PRIVATE_PEERS": "0"})),
    "old": (s_old, dict(relays=False)), "old-two": (s_old_two, dict(relays=False)), "old-server": (s_old_server, dict(relays=False)),
}


def quiet(folder):
    """After all of it: no address, no 16 hex digits and no name in a server's log."""
    bad = re.compile(rb"\b\d{1,3}(?:\.\d{1,3}){3}\b|[0-9a-f]{16}|alice|bob|carol", re.I)
    for log in (l for l in folder.glob("*/master*.log") if l.parent.name != "old-server"):  # 0.2.0 still wrote addresses
        for line in log.read_bytes().splitlines():
            found = bad.search(line.replace(str(folder).encode(), b""))
            if found: return {"ok": False, "why": f"{log.parts[-2]}: {line.decode(errors='replace')[:200]}"}
    return {"ok": True}


def inside(args):
    results, folder, slots = {}, Path(tempfile.mkdtemp(prefix="server-e2e-")), threading.Semaphore(max(1, args.jobs))

    def story(name):
        fn, kw = STORIES[name]
        if name.startswith("old") and not (args.old_bin and args.old_relay):
            results[name] = {"ok": False, "skipped": "needs --old-bin and --old-relay"}; return
        with slots:
            begun, net, world, err = time.monotonic(), Net(name, args.bin, folder), None, []
            net.old_bin = args.old_bin
            (folder / name).mkdir()
            try:
                world = LinkWorld(net, args.old_relay if name == "old-server" else args.relay, **kw)
                w = threading.Thread(target=lambda: le._run_story(fn, net, world, err), daemon=True)
                w.start(); w.join(DEADLINE)
                out = {"ok": False, "why": "did not end in time"} if w.is_alive() else {"ok": False, "why": str(err[0])[-300:]} if err else {"ok": True}
            except Exception as error: out = {"ok": False, "why": str(error)[-300:]}
            out["seconds"] = round(time.monotonic() - begun, 1)
            net.close()
            if world: world.close()
            results[name] = out

    names = [n for n in args.stories.split(",") if n != "quiet"]
    threads = [threading.Thread(target=story, args=(n,)) for n in names]
    for t in threads: t.start()
    for t in threads: t.join()
    results["quiet"] = quiet(folder)
    if args.log_dir:
        for log in folder.rglob("*.log"): shutil.copy(log, Path(args.log_dir) / "-".join(log.relative_to(folder).parts))
    ok = all(r["ok"] for r in results.values())
    print(json.dumps({"ok": ok, "stories": results}), flush=True)
    shutil.rmtree(folder, ignore_errors=True)
    os._exit(0 if ok else 1)


def main():
    p = argparse.ArgumentParser()
    for name in ("--bin", "--relay"): p.add_argument(name, required=True)
    for name in ("--old-bin", "--old-relay", "--log-dir"): p.add_argument(name)
    p.add_argument("--stories", default=",".join(STORIES)); p.add_argument("--jobs", type=int, default=4)
    p.add_argument("--inside", action="store_true", help=argparse.SUPPRESS)
    args = p.parse_args()
    for name in ("bin", "relay", "old_bin", "old_relay"):
        path = getattr(args, name)
        if path and not Path(path).is_file() or set(args.stories.split(",")) - set(STORIES) - {"quiet"}:
            print(json.dumps({"error": f"no such file or story ({name})"})); return 2
        if path: setattr(args, name, str(Path(path).resolve()))
    if args.inside: inside(args)
    space = ["unshare", "-nm"] if os.geteuid() == 0 else ["unshare", "-rnm"]
    if subprocess.run([*space, "sh", "-c", "mount -t tmpfs tmpfs /run && ip netns add probe"], capture_output=True).returncode:
        print(json.dumps({"ok": False, "skipped": "namespaces are not allowed here"})); return 77
    os.execvp(space[0], [*space, "sh", "-c", 'mount -t tmpfs tmpfs /run && exec "$@"', "sh", sys.executable, str(Path(__file__).resolve()), *sys.argv[1:], "--inside"])


if __name__ == "__main__":
    sys.exit(main())
