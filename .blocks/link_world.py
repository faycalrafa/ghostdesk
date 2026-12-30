#!/usr/bin/env python3
"""
name: link-world
summary: Shared symmetric-NAT and TLS-443 relay world on top of RelayWorld for link-e2e and server-e2e tests.
params: imported by link-e2e.py and server-e2e.py (no CLI)
effects: manages namespaces, nftables NAT/firewall rules, TLS fronts on port 443, and packet capture threads inside isolated netns
example: from link_world import LinkWorld, PacketCapture
"""
import hashlib, importlib.util, json, os, re, socket, struct, subprocess, sys, threading, time
from pathlib import Path

HERE = Path(__file__).resolve().parent
_rspec = importlib.util.spec_from_file_location("relay_e2e", HERE / "relay-e2e.py")
relay_e2e = importlib.util.module_from_spec(_rspec)
_rspec.loader.exec_module(relay_e2e)

net_e2e = relay_e2e.net_e2e
e2e, Net, reach, hub, account, internet = (
    relay_e2e.e2e, relay_e2e.Net, relay_e2e.reach,
    relay_e2e.hub, relay_e2e.account, relay_e2e.internet,
)
MASTERS, RELAYS = relay_e2e.MASTERS, relay_e2e.RELAYS
HTTP_PORT, TLS_PORT, STUN_PORT = relay_e2e.HTTP_PORT, relay_e2e.TLS_PORT, relay_e2e.STUN_PORT
dir_state, wait_dir = relay_e2e.dir_state, relay_e2e.wait_dir
NODE_TOKEN = "linke2e-node-token"


class PacketCapture:
    """AF_PACKET capture inside one namespace, checking payloads never appear in plaintext."""

    def __init__(self, ns_name, iface="lan0", max_bytes=48 << 20):
        self.ns_name, self.iface, self.max_bytes = ns_name, iface, max_bytes
        self.stop_ev = threading.Event()
        self.ready_ev = threading.Event()
        self.lock = threading.Lock()
        self.buf = bytearray()
        self.err = None
        self.thread = threading.Thread(target=self._run, daemon=True)
        self.thread.start()
        if not self.ready_ev.wait(5):
            raise RuntimeError(f"packet capture on {ns_name}:{iface} did not start")
        if self.err:
            raise self.err

    def _run(self):
        sock = None
        try:
            with open(f"/run/netns/{self.ns_name}") as ns:
                os.setns(ns.fileno(), os.CLONE_NEWNET)
            sock = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.ntohs(0x0003))
            sock.bind((self.iface, 0))
            sock.settimeout(0.2)
            self.ready_ev.set()
            while not self.stop_ev.is_set():
                try:
                    pkt = sock.recv(65535)
                except socket.timeout:
                    continue
                if not pkt:
                    continue
                with self.lock:
                    if len(self.buf) + len(pkt) <= self.max_bytes:
                        self.buf.extend(pkt)
        except Exception as exc:
            self.err = exc
            self.ready_ev.set()
        finally:
            if sock:
                sock.close()

    def stop(self):
        self.stop_ev.set()
        self.thread.join(3)

    def contains(self, needle):
        with self.lock:
            return needle in self.buf

    def size(self):
        with self.lock:
            return len(self.buf)


class LinkWorld(relay_e2e.RelayWorld):
    """RelayWorld with symmetric NAT routers, TLS-443 fronts, and ALLOW_PRIVATE_PEERS=1."""

    def __init__(self, net, relay_bin, relays=True, relay_subset=None, master_env=None,
                 relay_env=None, master_delay_ms=0, own_relay=True, public_url=True,
                 access="public", default_mbit=200, port_443=False):
        self.symmetric, self.master_delay_ms, self.own_relay = True, master_delay_ms, own_relay
        self.public_url, self.port_443, self.relay_env = public_url, port_443, dict(relay_env or {})
        self.relay_fronts, self.router_ips = {}, {}
        self.active_relays = RELAYS if relay_subset is None else relay_subset
        menv = {
            "ACCESS": access,
            "ALLOW_PRIVATE_PEERS": "1",
            "DEVICE_MBIT": str(default_mbit),
            "PUBLIC_DEVICE_MBIT": str(default_mbit),
            "MAX_MBIT": str(max(500, default_mbit * 2)),
        }
        if not own_relay:
            menv["OPEN_NODES"] = "0"
            menv["SIGNAL_AUTH_TOKEN"] = NODE_TOKEN
            self.relay_env.setdefault("SIGNAL_AUTH_TOKEN", NODE_TOKEN)
        if master_env:
            menv.update(master_env)
        # Initialize RelayWorld with relays=False so we control relay list, delays, and env.
        super().__init__(net, relay_bin, relays=False, master_env=menv)
        self.symmetric = True
        if self.port_443:
            self.masters_file.write_text(json.dumps({"version": 1, "updated_at": "2026-12-29", "masters": [
                {"id": mid, "signal_url": f"wss://{ip}:443/ws", "api_url": f"https://{ip}:443", "region": reg}
                for _, mid, ip, reg in MASTERS]}))
        if relays:
            for name, rid, ip, delay in self.active_relays:
                net.link(name, f"{ip}/24", "wan", "lan0")
                if delay > 0:
                    net.run(name, "tc", "qdisc", "add", "dev", "lan0", "root", "netem", "delay", f"{delay}ms")
                self.start_relay(name, rid, ip)

    def _start_front(self, name, listen_ip, port, target_port):
        front = subprocess.Popen(
            ["nsenter", f"--net=/run/netns/{self.net.story}-{name}", sys.executable, "-I",
             str(HERE / "tls-front.py"), "--listen", f"{listen_ip}:{port}",
             "--to", f"127.0.0.1:{target_port}", "--cert", str(self.mcert), "--key", str(self.mkey)],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True,
        )
        line = front.stdout.readline()
        e2e.need(f"tls-front {name}:{port}", line and json.loads(line).get("ok"), line)
        return front

    def start_master(self, name, mid, ip, reg):
        cdir = self.folder / f"cache-{name}"
        cdir.mkdir(exist_ok=True)
        self.caches[name] = cdir
        env = {
            "MODE": "all", "PORT": str(HTTP_PORT), "STUN_PORT": str(STUN_PORT),
            "MASTER_ID": mid, "NODE_ID": mid, "NODE_PUBLIC_IP": ip, "NODE_REGION": reg,
            "OPEN_NODES": "1", "ALLOW_PRIVATE_NODES": "1", "ALLOW_PRIVATE_PEERS": "1",
            "CHALLENGE_SECS": "10", "CACHE_DIR": str(cdir), "CACHE_LIMIT_MB": "50",
            **self.master_env,
        }
        if self.public_url:
            env.setdefault("PUBLIC_URL", f"https://{ip}:443")
        self.procs[name] = self._spawn(name, [self.relay_bin], env=env, log_name=name)
        if self.master_delay_ms > 0:
            self.net.run(name, "tc", "qdisc", "replace", "dev", "lan0", "root", "netem",
                         "delay", f"{self.master_delay_ms}ms")
        if self.port_443:
            self.fronts[name] = self._start_front(name, ip, 443, HTTP_PORT)
        else:
            self.fronts[name] = self._start_front(name, ip, TLS_PORT, HTTP_PORT)
            if self.public_url:
                self.relay_fronts[name] = self._start_front(name, ip, 443, HTTP_PORT)
        time.sleep(0.3)

    def stop_master(self, name):
        rf = self.relay_fronts.pop(name, None)
        if rf:
            rf.kill(); rf.wait()
        super().stop_master(name)

    def start_relay(self, name, rid, ip):
        cdir = self.folder / f"cache-{name}"
        cdir.mkdir(exist_ok=True)
        self.caches[name] = cdir
        env = {
            "MODE": "relay", "SIGNAL_URL": f"wss://{MASTERS[0][2]}:{TLS_PORT}/ws",
            "SSL_CERT_FILE": str(self.ca), "ALLOW_PRIVATE_NODES": "1", "ALLOW_PRIVATE_PEERS": "1",
            "NODE_ID": rid, "NODE_PUBLIC_IP": ip, "NODE_REGION": "eu-west",
            "STUN_PORT": str(STUN_PORT), "CACHE_DIR": str(cdir), "CACHE_LIMIT_MB": "50",
            "HEARTBEAT_INTERVAL_SECS": "5",
            "DEVICE_MBIT": self.master_env.get("DEVICE_MBIT", "200"),
            "PUBLIC_DEVICE_MBIT": self.master_env.get("PUBLIC_DEVICE_MBIT", "200"),
            "MAX_MBIT": self.master_env.get("MAX_MBIT", "500"),
            **self.relay_env,
        }
        self.procs[name] = self._spawn(name, [self.relay_bin], env=env, log_name=name)

    def stop_relay(self, name):
        p = self.procs.pop(name, None)
        if p:
            p.kill(); p.wait()

    def home(self, name):
        host = super().home(name)
        host.env["GHOSTDESK_TEST_CALL"] = "1"
        self.router_ips[name] = f"203.0.113.{self.homes + 1}"
        router = f"router-{name}"
        # Counters for TCP 443, other TCP, and UDP forwarded out wan.
        self.net.run(router, "nft", "add", "chain", "ip", "guard", "proto", "{ type filter hook forward priority 1; }")
        self.net.run(router, "nft", "add", "rule", "ip", "guard", "proto", "oifname", "out0", "tcp", "dport", "443", "counter", "comment", "tcp443")
        self.net.run(router, "nft", "add", "rule", "ip", "guard", "proto", "oifname", "out0", "tcp", "dport", "!=", "443", "counter", "comment", "tcpother")
        self.net.run(router, "nft", "add", "rule", "ip", "guard", "proto", "oifname", "out0", "meta", "l4proto", "udp", "counter", "comment", "udpout")
        self.net.run(router, "nft", "add", "chain", "ip", "guard", "udpblock", "{ type filter hook forward priority -1; }")
        self.net.run(router, "nft", "add", "chain", "ip", "guard", "directcut", "{ type filter hook forward priority -2; }")
        return host

    def set_router_symmetric(self, home_name, symmetric, forget=True):
        router = f"router-{home_name}"
        text = self.net.run(router, "nft", "-a", "list", "chain", "ip", "nat", "post")
        m = re.search(r"masquerade.*# handle (\d+)", text)
        how = "masquerade fully-random" if symmetric else "masquerade"
        if m:
            self.net.run(router, "nft", "replace", "rule", "ip", "nat", "post", "handle", m.group(1),
                         "oifname", "out0", *how.split())
        else:
            self.net.run(router, "nft", "flush", "chain", "ip", "nat", "post")
            self.net.run(router, "nft", "add", "rule", "ip", "nat", "post", "oifname", "out0", *how.split())
        if forget:
            self._forget_mappings(router)

    def _forget_mappings(self, router):
        """A router that changed its NAT kind starts with no mappings: masquerade forgets every
        mapping of a device that goes down and up (the old random ports would be advertised for ever)."""
        routes = [r for r in json.loads(self.net.run(router, "ip", "-j", "route", "show", "dev", "out0") or "[]")]
        self.net.run(router, "ip", "link", "set", "out0", "down")
        self.net.run(router, "ip", "link", "set", "out0", "up")
        have = json.loads(self.net.run(router, "ip", "-j", "route", "show", "dev", "out0") or "[]")
        for r in routes:
            if r in have or r.get("dst") == "default" and any(h.get("dst") == "default" for h in have):
                continue
            args = [r["dst"]] + (["via", r["gateway"]] if r.get("gateway") else [])
            try:
                self.net.run(router, "ip", "route", "add", *args, "dev", "out0")
            except RuntimeError:
                pass

    def set_direct_cut(self, home_name, other_ip, cut):
        """Simulate a strict router dropping established direct peer-to-peer UDP mappings."""
        router = f"router-{home_name}"
        self.net.run(router, "nft", "flush", "chain", "ip", "guard", "directcut")
        if cut:
            self.net.run(router, "nft", "add", "rule", "ip", "guard", "directcut",
                         "meta", "l4proto", "udp", "ip", "daddr", other_ip, "drop")
            self.net.run(router, "nft", "add", "rule", "ip", "guard", "directcut",
                         "meta", "l4proto", "udp", "ip", "saddr", other_ip, "drop")

    def set_udp_block(self, home_name, block):
        router = f"router-{home_name}"
        self.net.run(router, "nft", "flush", "chain", "ip", "guard", "udpblock")
        if block:
            self.net.run(router, "nft", "add", "rule", "ip", "guard", "udpblock",
                         "meta", "l4proto", "udp", "drop")

    def reset_proto_counters(self, home_name):
        router = f"router-{home_name}"
        self.net.run(router, "nft", "flush", "chain", "ip", "guard", "proto")
        self.net.run(router, "nft", "add", "rule", "ip", "guard", "proto", "oifname", "out0", "tcp", "dport", "443", "counter", "comment", "tcp443")
        self.net.run(router, "nft", "add", "rule", "ip", "guard", "proto", "oifname", "out0", "tcp", "dport", "!=", "443", "counter", "comment", "tcpother")
        self.net.run(router, "nft", "add", "rule", "ip", "guard", "proto", "oifname", "out0", "meta", "l4proto", "udp", "counter", "comment", "udpout")

    def proto_counters(self, home_name):
        text = self.net.run(f"router-{home_name}", "nft", "list", "chain", "ip", "guard", "proto")
        out = {"tcp443": 0, "tcpother": 0, "udpout": 0}
        for line in text.splitlines():
            for key in out:
                if f'comment "{key}"' in line and "counter packets " in line:
                    out[key] = int(line.split("counter packets ")[1].split()[0])
        return out

    def iface_bytes(self, ns_name, iface="lan0", direction="both"):
        raw = self.net.run(ns_name, "ip", "-s", "-j", "link", "show", iface)
        stats = json.loads(raw)[0]["stats64"]
        rx, tx = int(stats["rx"]["bytes"]), int(stats["tx"]["bytes"])
        return rx if direction == "rx" else tx if direction == "tx" else rx + tx

    def capture(self, ns_name, iface="lan0"):
        return PacketCapture(f"{self.net.story}-{ns_name}", iface)

    def close(self):
        for p in list(self.relay_fronts.values()):
            p.kill(); p.wait()
        self.relay_fronts.clear()
        super().close()


def device_id(host):
    """The id of a host: the start of the SHA-256 of its public key."""
    der = subprocess.run(["openssl", "pkey", "-in", next(host.config.glob("**/nearby-key.pem")), "-pubout", "-outform", "DER"], check=True, capture_output=True).stdout
    return hashlib.sha256(der).hexdigest()[:32]


def android_story(args, net, world):
    a, folder = world.public("pc"), net.folder / net.story / "phone-test"
    account(a, "alice"); internet(a, world); wait_dir(a, "master-1", 1, seconds=45)
    pc, code = hub(a), a.state()["code"].replace("-", "").lower()
    folder.mkdir()
    (folder / "host").write_text(f"{code} alice {device_id(a)}")
    (folder / "masters").write_text(world.masters_file.read_text())
    (folder / "servers").write_text(f"dht=203.0.113.250:9999;stun={','.join(world.ports['stun'])}\n")
    java = Path(os.environ["JAVA_HOME"], "bin")
    store = folder / "trust.p12"
    for alias, cert in (("relay", world.cert), ("masters", world.folder / "masters-ca.pem")):  # keytool reads one of a file
        subprocess.run([java / "keytool", "-importcert", "-noprompt", "-alias", alias, "-file", cert, "-keystore", store,
                        "-storetype", "PKCS12", "-storepass", "changeit"], check=True, capture_output=True)
    log = open(folder / "test.log", "w+")
    test = subprocess.Popen(
        ["nsenter", f"--net=/run/netns/{net.story}-pc", str(java / "java"),
         f"-Djava.library.path={args.lib}", f"-Djavax.net.ssl.trustStore={store}",
         "-Djavax.net.ssl.trustStorePassword=changeit", "-cp", args.classpath,
         "org.junit.runner.JUnitCore", "com.ghostdesk.android.RelayInteropTest"],
        env={**os.environ, "GHOSTDESK_RELAY_INTEROP": str(folder)}, stdout=log, stderr=log,
    )

    def step(name, look=None, seconds=45):
        def check():
            if test.poll() not in (None, 0):
                log.seek(0); raise RuntimeError(f"the phone failed before '{name}': " + " | ".join(x for x in log.read().splitlines() if "Error" in x or "Exception" in x)[:600])
            return (look or (folder / name).exists)()
        return e2e.wait(name, check, seconds)
    try:
        step("phone")
        text = next(line.split()[-1] for line in a.run("code")[1].splitlines() if line.startswith("Your code:"))
        (folder / "code.tmp").write_text(net_e2e.wrong_addresses(text))  # so that only the knock can lead there
        (folder / "code.tmp").rename(folder / "code")
        ask = step("the phone asks", lambda: next(iter(pc.state().get("asked", [])), None))
        pc.post("friend", key=ask["key"], op="accept")
        step("friends")
        code, text = a.run("nearby", "accept", step("the phone's file", a.waiting)["id"])
        e2e.need("accept", code == 0, text)
        step("switched")  # Wi-Fi gave way to another network
        e2e.need("the file of the phone", hashlib.sha256((a.down / "from-phone.bin").read_bytes()).hexdigest() == (folder / "sent").read_text(), "SHA-256")
        src = world.folder / "from-host.bin"
        src.write_bytes(os.urandom(3 << 20))
        (folder / "host-file-sha").write_text(hashlib.sha256(src.read_bytes()).hexdigest())
        send, begun = a.spawn("send", "--to", "Relay phone", src), time.monotonic()
        try: text = send.communicate(timeout=40)[0]
        except subprocess.TimeoutExpired: send.kill(); text = send.communicate()[0] + str(pc.device("Relay phone"))
        e2e.need("the file for the phone", send.returncode == 0 and "Sent." in text, (round(time.monotonic() - begun, 1), text))
        step("got-host"); step("mailed")
        (folder / "done").touch()
        e2e.need("RelayInteropTest", test.wait(30) == 0, (log.seek(0) or log.read())[-600:])
    finally:
        if test.poll() is None:
            test.kill(); test.wait()
