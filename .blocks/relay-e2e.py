#!/usr/bin/env python3
"""
name: relay-e2e
summary: Run built hosts and lightsout-relay masters/nodes in isolated namespaces with tc netem delays and check directory, failover, cache, limits, check, recheck (a second check keeps a relay on), own (a master's own relay carries a call), large (a job of 900 KiB comes back whole from a computer), relay, evict, and off stories.
params: --bin PATH (required; built with -DGHOSTDESK_TEST_HOOKS=ON), --relay PATH (required; lightsout-relay binary), --stories a,b (default all), --jobs N (stories at once, default 4), --log-dir DIR (keep logs)
effects: read, exec; own user, network and mount namespaces and temporary folders, away from the installed GhostDesk; nothing reaches the real Internet; exits 77 when namespaces are not allowed
example: python3 .blocks/relay-e2e.py --bin linux/build-hooks/ghostdesk-cli --relay dist/relay/lightsout-relay
"""
import argparse, base64, hashlib, hmac, importlib.util, json, os, shutil, socket, ssl, struct, subprocess, sys, tempfile, threading, time
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
_spec = importlib.util.spec_from_file_location("net_e2e", HERE / "net-e2e.py")
net_e2e = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(net_e2e)
World, hub, account, internet = net_e2e.World, net_e2e.hub, net_e2e.account, net_e2e.internet
e2e, Net, reach = net_e2e.e2e, net_e2e.Net, net_e2e.reach

STORY_DEADLINE = 240  # a node is listed after two challenges, and a host asks for the list once a minute
COOKIE = bytes.fromhex("2112a442")
SPKI_P256_PREFIX = bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d030107034200")
MASTERS = [("master1", "master-1", "203.0.113.20", "eu-west"), ("master2", "master-2", "203.0.113.21", "eu-central")]
RELAYS = [("r1", "relay-1", "203.0.113.31", 5), ("r2", "relay-2", "203.0.113.32", 20), ("r3", "relay-3", "203.0.113.33", 60)]
TLS_PORT, HTTP_PORT, STUN_PORT = 8443, 8080, 3478


def hub_raw(host, route, **body):
    code, text = host.http("POST", f"/api/hub/{route}", body=json.dumps(body), key=host.key(), origin=f"http://127.0.0.1:{host.port}")
    try: return code, json.loads(text) if text else {}
    except ValueError: return code, text

def cache_jobs(cache_dir):
    jobs = Path(cache_dir) / "jobs"
    return sum(1 for p in jobs.iterdir() if p.is_file() and not p.name.endswith(".new")) if jobs.is_dir() else 0

def stun_attr(t, v): return struct.pack(">HH", t, len(v)) + v + b"\x00" * ((-len(v)) % 4)

def stun_attrs(msg):
    if len(msg) < 20: return 0, {}
    mtype, mlen = struct.unpack(">HH", msg[:4])
    pos, end, out = 20, min(len(msg), 20 + mlen), {}
    while pos + 4 <= end:
        at, al = struct.unpack(">HH", msg[pos:pos + 4])
        out[at] = msg[pos + 4:pos + 4 + al]
        pos += 4 + al + ((-al) % 4)
    return mtype, out

def xor_addr(ip, port):
    return b"\x00\x01" + struct.pack(">H", port ^ struct.unpack(">H", COOKIE[:2])[0]) + bytes(a ^ b for a, b in zip(socket.inet_aton(ip), COOKIE))


def ws_call(ip, port, ca_file, master_id, msg, prove=True, timeout=10):
    ctx = ssl.create_default_context(cafile=str(ca_file))
    key = base64.b64encode(os.urandom(16)).decode()
    with socket.create_connection((ip, port), timeout=timeout) as raw:
        with ctx.wrap_socket(raw, server_hostname=ip) as sock:
            sock.settimeout(timeout)
            sock.sendall(f"GET /ws HTTP/1.1\r\nHost: {ip}:{port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n\r\n".encode())
            buf = b""
            while b"\r\n\r\n" not in buf:
                buf += sock.recv(4096)
            buf = buf.split(b"\r\n\r\n", 1)[1]

            def send(obj):
                data, mask = json.dumps(obj).encode(), os.urandom(4)
                n = len(data)
                head = bytearray([0x81]) + (bytes([0x80 | n]) if n < 126 else bytes([0xFE]) + struct.pack(">H", n) if n < 65536 else bytes([0xFF]) + struct.pack(">Q", n))
                sock.sendall(bytes(head) + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

            def recv():
                nonlocal buf
                while True:
                    while len(buf) < 2: buf += sock.recv(65536)
                    op, n, off = buf[0] & 0x0F, buf[1] & 0x7F, 2
                    if n == 126:
                        while len(buf) < 4: buf += sock.recv(65536)
                        n, off = struct.unpack(">H", buf[2:4])[0], 4
                    elif n == 127:
                        while len(buf) < 10: buf += sock.recv(65536)
                        n, off = struct.unpack(">Q", buf[2:10])[0], 10
                    while len(buf) < off + n: buf += sock.recv(65536)
                    data, buf = buf[off:off + n], buf[off + n:]
                    if op == 1: return json.loads(data.decode())
                    if op == 8: return None

            if prove:
                priv = ec.generate_private_key(ec.SECP256R1())
                pt = priv.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)
                dev = hashlib.sha256(SPKI_P256_PREFIX + pt).hexdigest()[:32]
                send({"type": "hello", "v": 1})
                nonce = recv()["nonce"]
                sig = priv.sign(f"lightsout-master-v1\n{master_id}\n{nonce}".encode(), ec.ECDSA(hashes.SHA256()))
                send({"type": "prove", "device": dev, "key": base64.b64encode(pt).decode(), "sig": base64.b64encode(sig).decode()})
                wel = recv()
                e2e.need("ws welcome", wel and wel.get("type") == "welcome", wel)
            send(msg)
            return recv()


def ask_master(net, world, msg, prove=True):
    """One question to the first master, from the outer network."""
    out = []

    def ask():
        with open(f"/run/netns/{net.story}-fakes") as ns: os.setns(ns.fileno(), os.CLONE_NEWNET)  # this thread alone
        try: out.append(ws_call(MASTERS[0][2], TLS_PORT, world.ca, MASTERS[0][1], msg, prove=prove))
        except Exception as error: out.append({"type": "failed", "why": repr(error)})
    worker = threading.Thread(target=ask)
    worker.start(); worker.join(30)
    return out[0] if out else None


def turn_send_1mib(server_ip, server_port, username, credential, peer_ip):
    """Allocate on server, create permission for peer, send 1 MiB through the relay."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as p:
        s.settimeout(5); p.settimeout(5)
        p.bind((peer_ip, 0))
        pport = p.getsockname()[1]
        s.sendto(struct.pack(">HH", 0x0003, 8) + COOKIE + os.urandom(12) + stun_attr(0x0019, b"\x11\x00\x00\x00"), (server_ip, server_port))
        mt, attrs = stun_attrs(s.recv(4096))
        if mt != 0x0113 or 0x0014 not in attrs or 0x0015 not in attrs:
            raise RuntimeError(f"turn 401 expected, got {mt:#x}")
        realm, nonce = attrs[0x0014].decode(), attrs[0x0015]
        key = hashlib.md5(f"{username}:{realm}:{credential}".encode()).digest()

        def signed(t, items):
            body = b"".join(items)
            head = struct.pack(">HH", t, len(body) + 24) + COOKIE + os.urandom(12) + body
            return head + stun_attr(0x0008, hmac.new(key, head, hashlib.sha1).digest())

        auth = [stun_attr(0x0006, username.encode()), stun_attr(0x0014, realm.encode()), stun_attr(0x0015, nonce)]
        s.sendto(signed(0x0003, [stun_attr(0x0019, b"\x11\x00\x00\x00"), *auth]), (server_ip, server_port))
        mt, attrs = stun_attrs(s.recv(4096))
        if mt != 0x0103 or 0x0016 not in attrs:
            raise RuntimeError(f"turn allocate failed: {mt:#x}")
        s.sendto(signed(0x0008, [stun_attr(0x0012, xor_addr(peer_ip, 0)), *auth]), (server_ip, server_port))
        mt, _ = stun_attrs(s.recv(4096))
        if mt != 0x0108:
            raise RuntimeError(f"turn permission failed: {mt:#x}")
        chunk = os.urandom(1024)
        for _ in range(1024):
            body = stun_attr(0x0012, xor_addr(peer_ip, pport)) + stun_attr(0x0013, chunk)
            s.sendto(struct.pack(">HH", 0x0016, len(body)) + COOKIE + os.urandom(12) + body, (server_ip, server_port))


class RelayWorld(World):
    def __init__(self, net, relay_bin, relays=True, master_env=None):
        super().__init__(net)
        self.master_env = master_env or {}
        self.relay_bin, self.folder = relay_bin, net.folder / net.story
        self.procs, self.fronts, self.caches, self.logs = {}, {}, {}, []
        cert, key = self.folder / "masters.pem", self.folder / "masters.key"
        san = ",".join(f"IP:{ip}" for _, _, ip, _ in MASTERS)
        # An authority and a certificate of its own: rustls takes no authority as a server.
        ca_key, ca_cert, csr, ext = (self.folder / f"masters-{n}" for n in ("ca.key", "ca.pem", "csr", "ext"))
        ext.write_text(f"subjectAltName={san}\nbasicConstraints=CA:FALSE\n")
        new = ["-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes"]
        for args in (["req", "-x509", *new, "-days", "2", "-subj", "/CN=masters-ca", "-keyout", ca_key, "-out", ca_cert],
                     ["req", *new, "-subj", "/CN=masters", "-keyout", key, "-out", csr],
                     ["x509", "-req", "-in", csr, "-CA", ca_cert, "-CAkey", ca_key, "-CAcreateserial", "-days", "2", "-extfile", ext, "-out", cert]):
            subprocess.run(["openssl", *map(str, args)], check=True, capture_output=True)
        self.ca = self.folder / "ca.pem"
        self.ca.write_bytes(self.cert.read_bytes() + b"\n" + ca_cert.read_bytes())
        self.mcert, self.mkey = cert, key
        self.masters_file = self.folder / "masters.json"
        self.masters_file.write_text(json.dumps({
            "version": 1, "updated_at": "2026-12-29",
            "masters": [{"id": mid, "signal_url": f"wss://{ip}:{TLS_PORT}/ws", "api_url": f"https://{ip}:{TLS_PORT}", "region": reg} for _, mid, ip, reg in MASTERS],
        }))
        for name, mid, ip, reg in MASTERS:
            net.link(name, f"{ip}/24", "wan", "lan0")
            self.start_master(name, mid, ip, reg)
        for name, rid, ip, delay in RELAYS if relays else []:
            net.link(name, f"{ip}/24", "wan", "lan0")
            net.run(name, "tc", "qdisc", "add", "dev", "lan0", "root", "netem", "delay", f"{delay}ms")
            self.start_relay(name, rid, ip)

    def _spawn(self, ns_name, cmd, env=None, log_name=None):
        log = open(self.folder / f"{log_name or ns_name}.log", "ab")
        self.logs.append(log)
        return subprocess.Popen(["nsenter", f"--net=/run/netns/{self.net.story}-{ns_name}", *cmd], env={**os.environ, **(env or {})}, stdout=log, stderr=log)

    def start_master(self, name, mid, ip, reg):
        cdir = self.folder / f"cache-{name}"
        cdir.mkdir(exist_ok=True)
        self.caches[name] = cdir
        env = {"MODE": "all", "PORT": str(HTTP_PORT), "STUN_PORT": str(STUN_PORT), "MASTER_ID": mid, "NODE_ID": mid,
               "NODE_PUBLIC_IP": ip, "NODE_REGION": reg, "OPEN_NODES": "1", "ALLOW_PRIVATE_NODES": "1", "ALLOW_PRIVATE_PEERS": "1", "ACCESS": "public",
               "CHALLENGE_SECS": "10", "CACHE_DIR": str(cdir), "CACHE_LIMIT_MB": "50", **self.master_env}
        self.procs[name] = self._spawn(name, [self.relay_bin], env=env, log_name=name)
        front = subprocess.Popen(["nsenter", f"--net=/run/netns/{self.net.story}-{name}", sys.executable, "-I", str(HERE / "tls-front.py"),
                                  "--listen", f"{ip}:{TLS_PORT}", "--to", f"127.0.0.1:{HTTP_PORT}", "--cert", str(self.mcert), "--key", str(self.mkey)],
                                 stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        line = front.stdout.readline()
        e2e.need(f"tls-front {name}", line and json.loads(line).get("ok"), line)
        self.fronts[name] = front

    def stop_master(self, name):
        for store in (self.fronts, self.procs):
            p = store.pop(name, None)
            if p: p.kill(); p.wait()

    def start_relay(self, name, rid, ip):
        cdir = self.folder / f"cache-{name}"
        cdir.mkdir(exist_ok=True); self.caches[name] = cdir
        env = {"MODE": "relay", "SIGNAL_URL": f"wss://{MASTERS[0][2]}:{TLS_PORT}/ws", "SSL_CERT_FILE": str(self.ca),
               "ALLOW_PRIVATE_NODES": "1", "ALLOW_PRIVATE_PEERS": "1", "NODE_ID": rid, "NODE_PUBLIC_IP": ip, "NODE_REGION": "eu-west",
               "STUN_PORT": str(STUN_PORT), "CACHE_DIR": str(cdir), "CACHE_LIMIT_MB": "50", "HEARTBEAT_INTERVAL_SECS": "5"}
        self.procs[name] = self._spawn(name, [self.relay_bin], env=env, log_name=name)

    def env(self, host):
        super().env(host)
        host.env.update({"SSL_CERT_FILE": str(self.ca), "GHOSTDESK_TEST_MASTERS": str(self.masters_file),
                         "GHOSTDESK_TEST_FAST": "1", "GHOSTDESK_RELAY_BIN": self.relay_bin})

    def master_packets(self, home_name):
        return int(self.net.run(f"router-{home_name}", "nft", "list", "chain", "ip", "guard", "masters").split("counter packets ")[1].split()[0])

    def home(self, name):
        host = super().home(name)
        self.net.run(f"router-{name}", "nft", "add", "chain", "ip", "guard", "masters", "{ type filter hook forward priority 0; }")
        self.net.run(f"router-{name}", "nft", "add", "rule", "ip", "guard", "masters", "ip", "daddr", "{ 203.0.113.20, 203.0.113.21 }", "counter")
        return host

    def all_cache_counts(self): return {k: cache_jobs(v) for k, v in self.caches.items()}

    def close(self):
        for p in list(self.fronts.values()) + list(self.procs.values()): p.kill(); p.wait()
        for f in self.logs: f.close()
        super().close()


def dir_state(host):
    return net_e2e.net_state(host).get("directory") or {}


def wait_dir(host, source_id=None, min_relays=0, seconds=100):  # past the next question, a minute after the first
    def look():
        d = dir_state(host)
        return d.get("state") == "ready" and (not source_id or (d.get("source") or {}).get("id") == source_id) and len(d.get("relays", [])) >= min_relays
    return e2e.wait(f"{host.home.name} directory {source_id or ''}", look, seconds)


def wait_caches(host, count, seconds=100):
    return e2e.wait(f"{count} caching nodes with a distance", lambda: len([c for c in dir_state(host).get("caches", []) if c["rtt"] is not None]) >= count, seconds)


def node_state(host): return hub(host).state()["services"]["node"]


def checked(host, after=0, seconds=100):
    """The check that ended after `after`; the second one waits a minute for the master."""
    return e2e.wait(f"{host.home.name} check", lambda: (lambda c: c if c.get("state") == "done" and c["at"] != after else None)(node_state(host).get("check", {})), seconds)


def s_directory(net, world):
    a = world.home("alice")
    account(a, "alice"); internet(a, world)
    wait_dir(a, "master-1", 4)
    relays = [r["endpoint"] for r in dir_state(a)["relays"]]
    e2e.need("the master, then 5, 20 and 60 ms", relays == [f"{ip}:{STUN_PORT}" for ip in (MASTERS[0][2], *(r[2] for r in RELAYS))], relays)


def s_failover(net, world):
    a = world.home("alice")
    account(a, "alice"); internet(a, world)
    wait_dir(a, "master-1")
    world.stop_master("master1")
    wait_dir(a, "master-2", seconds=60)
    world.start_master(*MASTERS[0])
    wait_dir(a, "master-1", seconds=45)


def s_cache(net, world):
    a, b = world.home("alice"), world.home("bob")
    account(a, "alice"); account(b, "bob"); a.stop(); b.stop()
    net_e2e.friends_first(world, a, b)
    a.start(); internet(a, world); wait_caches(a, 4)
    pc = hub(a)
    pc.post("chat/send", id=e2e.wait("thread", lambda: pc.thread("bob"))["id"], text="cached-job")
    e2e.wait("exactly 3 nodes", lambda: sum(1 for v in world.all_cache_counts().values() if v == 1) == 3, 60)
    a.stop()
    b.start(); internet(b, world); wait_dir(b, "master-1")
    far = hub(b)
    reach.heard(far, "alice", "cached-job", 45)
    e2e.need("once", len(far.said("alice", "cached-job")) == 1, far.messages("alice"))
    e2e.wait("all nodes empty", lambda: all(v == 0 for v in world.all_cache_counts().values()), 45)
    a.start(); internet(a, world); wait_dir(a, "master-1")
    e2e.wait("delivered", lambda: reach.state_of(pc, "bob", "cached-job") in (["delivered"], ["seen"]), 45)


def s_limits(net, world):
    a, b = world.home("alice"), world.home("bob")
    account(a, "alice"); account(b, "bob"); a.stop(); b.stop()
    net_e2e.friends_first(world, a, b)
    a.start(); internet(a, world); wait_caches(a, 4)
    pc = hub(a)
    tid = e2e.wait("thread", lambda: pc.thread("bob"))["id"]
    for i in range(6):
        f = net.folder / net.story / f"pic-{i}.bin"
        f.write_bytes(os.urandom(1 << 20))
        pc.post("chat/file", id=tid, path=str(f))
    time.sleep(25)
    kept = sorted(world.all_cache_counts().values())
    e2e.need("three nodes with 4 pictures each, under 5 MiB", kept == [0, 0, 4, 4, 4], kept)
    b.start(); internet(b, world); wait_dir(b, "master-1")
    e2e.wait("all 6 arrived", lambda: len([m for m in hub(b).messages("alice") if m.get("file")]) >= 6, 60)


def s_check(net, world):
    a, c = world.home("alice"), world.public("carol")
    account(a, "alice"); account(c, "carol")
    internet(a, world); internet(c, world)
    wait_dir(a, "master-1"); wait_dir(c, "master-1")
    hub(a).post("node/check"); hub(c).post("node/check")
    chk_a, chk_c = checked(a), checked(c)
    e2e.need("behind router is cache", chk_a.get("tier") == "cache", chk_a)
    code, _ = hub_raw(a, "node/set", relay=True)
    e2e.need("router relay 409", code == 409, code)
    e2e.need("public is full", chk_c.get("tier") == "full", chk_c)


def s_recheck(net, world):
    c = world.public("carol")
    account(c, "carol"); internet(c, world); wait_dir(c, "master-1")
    begun = time.monotonic()
    hub(c).post("node/check")
    first = checked(c)
    e2e.need("public is full", first["tier"] == "full", first)
    hub(c).post("node/set", on=True, relay=True)
    e2e.wait("listed as a relay", lambda: node_state(c)["listed"]["relay"], 60)
    time.sleep(max(0, 61 - (time.monotonic() - begun)))
    hub(c).post("node/check")
    again = checked(c, first["at"])
    e2e.need("still full", again["tier"] == "full", again)
    time.sleep(2)
    chores = node_state(c)["chores"]
    e2e.need("both chores stay on", chores["relay"]["on"] and chores["cache"]["on"], chores)


def s_own(net, world):
    a = world.home("alice")
    account(a, "alice"); internet(a, world); wait_dir(a, "master-1", 1)
    turn = ask_master(net, world, {"type": "turn", "node_id": MASTERS[0][1]})
    e2e.need("credentials for the master's own relay", turn and turn.get("type") == "turn", turn)
    turn_client(net, MASTERS[0][2], turn)


def s_large(net, world):
    """No server keeps anything here: what bob gets comes from carol's computer."""
    a, b, c = world.home("alice"), world.home("bob"), world.public("carol")
    account(a, "alice"); account(b, "bob"); account(c, "carol"); a.stop(); b.stop()
    net_e2e.friends_first(world, a, b)
    internet(c, world); wait_dir(c, "master-1")
    hub(c).post("node/check"); checked(c)
    hub(c).post("node/set", on=True)
    e2e.wait("carol listed", lambda: node_state(c)["listed"]["cache"], 60)
    a.start(); internet(a, world); wait_caches(a, 1)
    pc = hub(a)
    tid = e2e.wait("thread", lambda: pc.thread("bob"))["id"]
    f = net.folder / net.story / "large.bin"
    f.write_bytes(os.urandom(900 << 10))
    pc.post("chat/file", id=tid, path=str(f))
    e2e.wait("carol keeps it", lambda: node_state(c)["jobs"] == 1, 90)
    a.stop()
    b.start(); internet(b, world); wait_dir(b, "master-1")
    e2e.wait("bob has it whole", lambda: any((m.get("file") or {}).get("size") == 900 << 10 for m in hub(b).messages("alice")), 45)
    e2e.wait("carol keeps nothing more", lambda: node_state(c)["jobs"] == 0, 30)


def turn_client(net, ip, turn):
    cmd = [sys.executable, str(Path(__file__).resolve()), "--turn-client", ip, str(STUN_PORT), turn["username"], turn["credential"], net_e2e.FAKES]
    r = subprocess.run(["nsenter", f"--net=/run/netns/{net.story}-fakes", *cmd], capture_output=True, text=True, timeout=30)
    e2e.need("turn send 1 MiB", r.returncode == 0, r.stderr or r.stdout)


def s_relay(net, world):
    a, c = world.home("alice"), world.public("carol")
    account(a, "alice"); account(c, "carol")
    internet(a, world); internet(c, world)
    wait_dir(a, "master-1"); wait_dir(c, "master-1")
    hub(c).post("node/check")
    e2e.wait("carol full", lambda: hub(c).state()["services"]["node"].get("check", {}).get("tier") == "full", 60)
    hub(c).post("node/set", relay=True)
    cid = e2e.wait("carol listed", lambda: next((r["id"] for r in dir_state(a).get("relays", []) if r["endpoint"].startswith("203.0.113.50:")), None), 60)
    turn = ask_master(net, world, {"type": "turn", "node_id": cid})
    e2e.need("turn creds", turn and turn.get("type") == "turn", turn)
    turn_client(net, "203.0.113.50", turn)
    traffic = e2e.wait("traffic row", lambda: next((row for row in (hub_raw(c, "node/traffic")[1] or {}).get("rows", []) if row.get("via") == "relay"), None), 15)
    e2e.need("traffic link", "203.0.113." in traffic.get("link", ""), traffic)
    for log_path in (c.config / "node/node.log", c.home / "host.log"):
        if log_path.exists():
            e2e.need("no address in log", "203.0.113." not in log_path.read_text(errors="ignore"), str(log_path))


def s_evict(net, world):
    a = world.home("alice")
    account(a, "alice"); internet(a, world)
    wait_dir(a, "master-1", 3)
    name, rid, ip, _ = RELAYS[1]
    net.run(name, "nft", "-f", "-", typed="table ip cut {\n chain out {\n  type filter hook output priority 0;\n  policy drop;\n }\n}\n")
    e2e.wait("evicted from dir", lambda: all(r["id"] != rid for r in dir_state(a).get("relays", [])), 110)
    net.run(name, "nft", "delete", "table", "ip", "cut")
    ans = ask_master(net, world, {"type": "register", "node_id": rid, "endpoint": f"{ip}:{STUN_PORT}", "capabilities": ["stun", "turn"]}, prove=False)
    e2e.need("re-register refused", ans and ans.get("type") in ("evicted", "error"), ans)


def s_off(net, world):
    a = world.home("alice")
    (a.config / "internet.json").write_text('{"on":false}')
    account(a, "alice")
    time.sleep(8)
    e2e.need("state off", net_e2e.net_state(a)["state"] == "off", net_e2e.net_state(a))
    e2e.need("no packets to masters", world.master_packets("alice") == 0, world.master_packets("alice"))


STORIES = {"directory": s_directory, "failover": s_failover, "cache": s_cache, "limits": s_limits, "check": s_check, "recheck": s_recheck, "own": s_own, "large": s_large, "relay": s_relay, "evict": s_evict, "off": s_off}
# Without the three server nodes, and with what the masters get besides.
ALONE = {"recheck": {}, "own": {}, "large": {"CACHE_DIR": ""}}


def inside(args):
    names, results, nets = args.stories.split(","), {}, []
    folder = Path(tempfile.mkdtemp(prefix="relay-e2e-"))
    slots = threading.Semaphore(max(1, args.jobs))

    def story(name):
        with slots:
            t = time.monotonic()
            net, world, err = Net(name, args.bin, folder), None, []
            (folder / name).mkdir()
            nets.append(net)
            try:
                world = RelayWorld(net, args.relay, relays=name not in ALONE, master_env=ALONE.get(name))

                def run():
                    try: STORIES[name](net, world)
                    except Exception as exc: err.append(exc)
                worker = threading.Thread(target=run, daemon=True)
                worker.start(); worker.join(STORY_DEADLINE)
                out = {"ok": False, "why": "did not end in time"} if worker.is_alive() else ({"ok": False, "why": str(err[0])[-300:]} if err else {"ok": True})
            except Exception as error:
                out = {"ok": False, "why": str(error)[-300:]}
            out["seconds"] = round(time.monotonic() - t, 1)
            net.close()
            if world: world.close()
            results[name] = out

    threads = [threading.Thread(target=story, args=(n,)) for n in names]
    for worker in threads: worker.start()
    for worker in threads: worker.join()
    for net in nets: net.close()
    if args.log_dir:
        Path(args.log_dir).mkdir(parents=True, exist_ok=True)
        for log in folder.glob("*/*.log"):
            shutil.copy(log, Path(args.log_dir) / f"{log.parts[-2]}-{log.name}")
    ok = all(results[n]["ok"] for n in names)
    print(json.dumps({"ok": ok, "stories": {n: results[n] for n in names}}), flush=True)
    shutil.rmtree(folder, ignore_errors=True)
    os._exit(0 if ok else 1)


def main():
    if len(sys.argv) == 7 and sys.argv[1] == "--turn-client":
        turn_send_1mib(sys.argv[2], int(sys.argv[3]), sys.argv[4], sys.argv[5], sys.argv[6])
        return 0
    p = argparse.ArgumentParser()
    p.add_argument("--bin", required=True); p.add_argument("--relay", required=True)
    p.add_argument("--stories", default=",".join(STORIES)); p.add_argument("--log-dir"); p.add_argument("--jobs", type=int, default=4)
    p.add_argument("--inside", action="store_true", help=argparse.SUPPRESS)
    args = p.parse_args()
    args.bin, args.relay = str(Path(args.bin).resolve()), str(Path(args.relay).resolve())
    if not Path(args.bin).is_file() or not Path(args.relay).is_file() or set(args.stories.split(",")) - set(STORIES):
        print(json.dumps({"error": "no such binary, relay or story"})); return 2
    if args.inside: inside(args)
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
