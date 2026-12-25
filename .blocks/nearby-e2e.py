#!/usr/bin/env python3
"""
name: nearby-e2e
summary: Run two built hosts in an isolated network and check nearby sharing through the command line: discovery, send, accept, refuse, disguised names, hide, access rules, and a host whose device key is damaged.
params: --bin PATH (required), --mb N (size of the sent file, default 8), --android (instead run the Android code of NearbyInteropTest against one host; needs JAVA_HOME)
effects: read, exec; everything runs in its own network and temporary folders, away from the installed GhostDesk and the desktop session; --android also writes android/app/build
example: python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli --android
"""
import argparse, hashlib, http.client, json, os, socket, ssl, struct, subprocess, sys, tempfile, time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOKEN = "e2e-throwaway-token-0123456789"  # dies with the test hosts
# Loopback carries the announcements. Hiding /run keeps the hosts away from the real tailscaled and D-Bus.
SETUP = "ip link set lo up && ip link set lo multicast on && ip route add 224.0.0.0/4 dev lo && mount -t tmpfs tmpfs /run && exec \"$@\""
NOTIFY = "#!/bin/sh\nprintf '%s|' \"$@\" >> \"$HOME/notify.log\"\ncase \" $* \" in *' -p '*) echo 7;; esac\n"


def wait(what, check, seconds=15):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        got = check()
        if got: return got
        time.sleep(0.1)
    raise RuntimeError(f"timed out: {what}")


def need(what, ok, detail=""):
    if not ok: raise RuntimeError(f"{what}: {str(detail)[-300:]}")


class Host:
    def __init__(self, binary, home, port):
        self.bin, self.home, self.port, self.down = binary, home, port, home / "down"
        self.config = home / "config" / "ghostdesk"
        for d in (self.down, self.config, home / "run", home / "bin"): d.mkdir(parents=True, mode=0o700)
        (home / "bin" / "notify-send").write_text(NOTIFY); (home / "bin" / "notify-send").chmod(0o755)
        (self.config / "settings.json").write_text(json.dumps({"directNetwork": {"enabled": True, "port": port + 1, "token": TOKEN}}))
        self.env = {"PATH": f"{home / 'bin'}:/usr/bin:/bin", "HOME": str(home), "LANG": "C.UTF-8", "XDG_CONFIG_HOME": str(home / "config"),
                    "XDG_DOWNLOAD_DIR": str(self.down), "XDG_RUNTIME_DIR": str(home / "run"), "XDG_DATA_HOME": str(home / "data"),
                    "DBUS_SESSION_BUS_ADDRESS": "unix:path=/nonexistent", "DBUS_SYSTEM_BUS_ADDRESS": "unix:path=/nonexistent",
                    "GHOSTDESK_NO_OTA_REEXEC": "1", "GHOSTDESK_OTA_DIR": str(home / "ota"), "GHOSTDESK_UPDATE_URL": "http://127.0.0.1:9/"}
        self.proc = None

    def start(self):
        self.log = open(self.home / "host.log", "a+")
        self.proc = subprocess.Popen([self.bin, "up", "--foreground", "--port", str(self.port), "--no-serve", "--no-qr", "--web-dir", str(ROOT / "web")],
                                     env=self.env, stdout=self.log, stderr=self.log, stdin=subprocess.DEVNULL)
        wait("host start", lambda: self.http("GET", "/api/status")[0] == 200)

    def stop(self):
        """Seconds until the host is gone."""
        if not self.proc: return 0
        t, proc, self.proc = time.monotonic(), self.proc, None
        proc.terminate()
        try: proc.wait(10)
        except subprocess.TimeoutExpired: proc.kill(); proc.wait(); raise RuntimeError("host did not stop")
        need("host exit code", proc.returncode == 0, proc.returncode)
        return round(time.monotonic() - t, 2)

    def argv(self, *args): return [self.bin, args[0], "--port", str(self.port), *map(str, args[1:])]

    def run(self, *args):
        r = subprocess.run(self.argv(*args), env=self.env, capture_output=True, text=True, timeout=20)
        return r.returncode, r.stdout + r.stderr

    def spawn(self, *args): return subprocess.Popen(self.argv(*args), env=self.env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)

    def state(self):
        code, text = self.run("nearby", "--json")
        return json.loads(text) if code == 0 else {"devices": [], "transfers": []}

    def waiting(self): return next((t for t in self.state()["transfers"] if t["incoming"] and t["state"] == "waiting"), None)

    def http(self, method, path, port=None, body=None, **headers):
        port = port or self.port
        if "key" in headers: headers = {"X-GhostDesk-Local": headers["key"], **({"Origin": headers["origin"]} if "origin" in headers else {})}
        elif port == self.port and path == "/api/status": headers = {"X-GhostDesk-Local": self.key()}
        try:
            c = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
            c.request(method, path, body, headers); r = c.getresponse(); return r.status, r.read().decode()
        except OSError: return 0, ""

    def share_ports(self):
        """TCP ports the host listens on for nearby sharing: every one except its own two."""
        inodes = {os.readlink(f)[8:-1] for f in Path(f"/proc/{self.proc.pid}/fd").iterdir() if os.path.islink(f) and os.readlink(f).startswith("socket:")}
        rows = [x.split() for x in Path("/proc/net/tcp").read_text().splitlines()[1:]]
        ports = {int(r[1].split(":")[1], 16) for r in rows if r[3] == "0A" and r[9] in inodes}
        return sorted(ports - {self.port, self.port + 1})

    def key(self):
        found = [p for p in self.config.iterdir() if "key" in p.name and p.suffix not in (".pem", ".lock")]
        return found[0].read_text().strip() if found else ""


def access(a):
    """Who may not use the routes."""
    direct = a.port + 1
    out = {"directNoLogin": a.http("GET", "/api/nearby", direct)[0],
           "directLoggedIn": a.http("GET", "/api/nearby", direct, Cookie=f"tr_auth={TOKEN}")[0],
           "noLocalKey": a.http("GET", "/api/nearby")[0],
           "otherOrigin": a.http("POST", "/api/nearby/visible", None, '{"visible":false}', key=a.key(), origin="http://evil.example")[0],
           "local": a.http("GET", "/api/nearby", key=a.key())[0]}
    need("access", out == {"directNoLogin": 401, "directLoggedIn": 403, "noLocalKey": 403, "otherOrigin": 403, "local": 200}, out)
    return out


def scenario(binary, td, mb):
    a, b, out = Host(binary, td / "a", 17682), Host(binary, td / "b", 17692), {}
    try:
        a.start(); b.start(); t = time.monotonic()
        dev = wait("discovery", lambda: a.state()["devices"] and b.state()["devices"] and a.state()["devices"][0])
        out["discoverySeconds"] = round(time.monotonic() - t, 1)
        me = b.state(); need("device code", dev["code"] == me["code"] and dev["name"] == me["name"], dev)
        need("list", dev["code"] in a.run("nearby")[1], "code not shown")
        out["access"] = access(a)

        big, small = td / "big file.bin", td / "-dash & <i>.txt"
        big.write_bytes(os.urandom(mb << 20)); small.write_text("hello")
        send = a.spawn("send", "--to", dev["name"], big, small)
        req = wait("request", b.waiting)
        need("request", (req["count"], req["code"], req["file"]) == (2, a.state()["code"], big.name), req)
        wait("notification", lambda: (b.home / "notify.log").exists() and req["code"] in (b.home / "notify.log").read_text())
        need("waiting list", req["id"] in b.run("nearby")[1])
        code, text = b.run("nearby", "accept", req["id"]); need("accept", code == 0, text)
        text = send.communicate(timeout=30)[0]; need("send", send.returncode == 0 and "Sent." in text, text)
        for f in (big, small):
            need("SHA-256", hashlib.sha256((b.down / f.name).read_bytes()).digest() == hashlib.sha256(f.read_bytes()).digest(), f.name)
        code, text = b.run("nearby", "accept", req["id"]); need("late answer", code == 1 and "ended" in text, text)

        send = a.spawn("send", "--to", dev["code"].lower(), small)
        b.run("nearby", "refuse", wait("second request", b.waiting)["id"])
        text = send.communicate(timeout=30)[0]; need("refuse", send.returncode == 1 and "refused" in text, text)
        send = a.spawn("send", "--to", dev["code"], small)
        wait("third request", b.waiting); send.terminate(); text = send.communicate(timeout=30)[0]
        need("cancel", send.returncode == 1 and "cancelled" in text and not b.waiting(), text)

        fake = td / "photo.jpg · 2.1 MB · Code 3F2A-91BC-44D0\u2028\u2028\u2028\u202Egpj.exe"; fake.write_text("x")
        send = a.spawn("send", "--to", dev["code"], fake)
        req = wait("disguised request", b.waiting); text = b.run("nearby")[1]
        need("disguised name", f"{req['id']}  A nearby device wants to send 1 file\n    Code {req['code']} · 1 byte · \"" in text and not set(text) & set("\u2028\u202E") and "3F2A" not in text and "gpj.exe" in text, text)
        b.run("nearby", "refuse", req["id"]); send.communicate(timeout=30)

        (td / "link").symlink_to(small)
        for args in (("send", "--to", dev["name"], td / "link"), ("send", "--to", dev["name"], td), ("send", "--to", "nobody", small)):
            code, text = a.run(*args); need("rejected", code == 1 and text.strip(), args)
        for cmd in ("send", "nearby"):
            code, text = a.run(cmd, "x", "--help"); need("help", code == 0 and text.startswith("Usage:"), text)

        need("off", b.run("nearby", "off")[0] == 0)
        wait("hidden", lambda: not a.state()["devices"]); wait("closed port", lambda: b.share_ports() == [])
        need("saved", json.loads((b.config / "nearby.json").read_text()) == {"visible": False})
        out["stopSeconds"] = b.stop(); b.start()
        need("still hidden", b.state()["visible"] is False)
        need("still closed", b.share_ports() == [], b.share_ports())
        need("on", b.run("nearby", "on")[0] == 0); wait("visible again", lambda: a.state()["devices"]); need("open port", len(b.share_ports()) == 1)
        need("same device", a.state()["devices"][0]["id"] == dev["id"])

        a.stop(); (a.config / "nearby-key.pem").write_text("damaged"); a.start()
        code, text = a.run("nearby"); need("damaged key", code == 1 and "not available" in text, text)
        need("log", "[nearby] unavailable:" in (a.home / "host.log").read_text())
        a.stop(); b.stop()
        return {"ok": True, **out}
    finally:
        for h in (a, b):
            if h.proc: h.proc.kill(); h.proc.wait()


def announce(ident, port):
    """What a phone's discovery service would send."""
    name = lambda *labels: b"".join(bytes([len(x)]) + x.encode() for x in labels) + b"\0"
    service, me = ("_ghostdesk-share", "_tcp", "local"), f"GhostDesk {ident}"
    record = lambda owner, kind, data: owner + struct.pack(">HHIH", kind, 1, 120, len(data)) + data
    texts = b"".join(bytes([len(x)]) + x for x in (b"v=1", f"id={ident}".encode(), "name=Zoé's phone".encode(), b"type=phone"))
    packet = struct.pack(">6H", 0, 0x8400, 0, 4, 0, 0) + record(name(*service), 12, name(me, *service)) \
        + record(name(me, *service), 33, struct.pack(">3H", 0, 0, port) + name("phone", "local")) \
        + record(name(me, *service), 16, texts) + record(name("phone", "local"), 1, socket.inet_aton("127.0.0.1"))
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        for option in (socket.SO_REUSEADDR, socket.SO_REUSEPORT): s.setsockopt(socket.SOL_SOCKET, option, 1)
        s.bind(("", 5353)); s.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton("127.0.0.1"))
        s.sendto(packet, ("224.0.0.251", 5353))


def identity(cert):
    """Device id: from the public key, which our own certificates hold in this one form."""
    at = cert.index(bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d03010703420004"))
    return hashlib.sha256(cert[at:at + 91]).hexdigest()[:32]


def hello(pem, port):
    """What a phone at 100.64.0.1 answers to the shared hello message, sent with the host's key."""
    context = ssl.SSLContext(ssl.PROTOCOL_TLS_CLIENT); context.check_hostname = False; context.verify_mode = ssl.CERT_NONE
    context.load_cert_chain(pem)
    body = (ROOT / "tests/fixtures/nearby-hello.json").read_bytes().splitlines()[0]
    with context.wrap_socket(socket.create_connection(("100.64.0.1", port), 10)) as s:
        s.sendall(struct.pack(">I", len(body)) + body)
        with s.makefile("rb") as f: return json.loads(f.read(struct.unpack(">I", f.read(4))[0]))


def build_android():
    """Class path of the Android JVM tests. Built outside: Gradle's locks do not work across networks."""
    script = """allprojects { tasks.register("printTestClasspath") {
        def files = project.provider { tasks.getByName("testDebugUnitTest").classpath }
        dependsOn files
        doLast { println "CLASSPATH=" + files.get().asPath } } }"""
    with tempfile.NamedTemporaryFile("w", suffix=".gradle") as f:
        f.write(script); f.flush()
        r = subprocess.run(["./gradlew", "-q", "--no-configuration-cache", "-I", f.name, ":app:printTestClasspath"], cwd=ROOT / "android", capture_output=True, text=True)
    found = [x[10:] for x in r.stdout.splitlines() if x.startswith("CLASSPATH=")]
    need("Android build", r.returncode == 0 and found, r.stderr)
    return found[0]


def android(binary, td, mb, classpath):
    """The Linux side of NearbyInteropTest, step by step."""
    host, big, empty = Host(binary, td / "a", 17682), td / "big.bin", td / "empty"
    big.write_bytes(os.urandom(mb << 20)); empty.touch(); test = None
    subprocess.run(["ip", "addr", "add", "100.64.0.1/32", "dev", "lo"], check=True)
    try:
        host.start(); wait("identity", lambda: host.state().get("code"))
        pem = (host.config / "nearby-key.pem").read_text()
        cert = ssl.PEM_cert_to_DER_cert(pem[pem.index("-----BEGIN CERTIFICATE"):])
        (td / "host").write_text(f"{identity(cert)} 7445")
        log = open(td / "test.log", "w+")
        test = subprocess.Popen([Path(os.environ["JAVA_HOME"], "bin/java"), "-cp", classpath, "org.junit.runner.JUnitCore", "com.ghostdesk.android.NearbyInteropTest"],
                                env={**os.environ, "GHOSTDESK_NEARBY_INTEROP": str(td)}, stdout=log, stderr=log, stdin=subprocess.DEVNULL)

        def step(what, check, seconds=20):
            def look():
                got = check()
                if not got and test.poll() is not None: raise RuntimeError(f"{what}: Android test ended: {(td / 'test.log').read_text()[:600]}")
                return got
            return wait(what, look, seconds)

        for answer in ("accept", "refuse", "cancel"):
            req = step("request from Android", host.waiting, 90)
            need("request", (req["count"], req["name"], req["type"]) == (2, "Zoé's phone", "phone"), req)
            if answer == "cancel":
                code, text = host.http("POST", "/api/nearby/cancel", body=json.dumps({"transfer": req["id"]}), key=host.key()); code = code != 200
            else: code, text = host.run("nearby", answer, req["id"])
            need(answer, code == 0, text)
            step("answered", lambda: not (host.waiting() or {}).get("id") == req["id"])
        need("SHA-256", hashlib.sha256((host.down / "from phone.bin").read_bytes()).digest() == hashlib.sha256(big.read_bytes()).digest())
        ident, port = step("phone", lambda: (td / "phone").exists() and (td / "phone").read_text().split())
        step("discovery", lambda: announce(ident, int(port)) or host.state()["devices"])
        for files, code, text in (((big, empty), 0, "Sent."), ((empty,), 1, "refused"), ((big,), 1, "cancelled")):
            r = host.run("send", "--to", "Zoé's phone", *files); need("send to Android", r[0] == code and text in r[1], r)
        step("hello", lambda: (td / "ask").exists())
        answer = hello(host.config / "nearby-key.pem", int(port))
        need("hello", answer == {"type": "hello", "name": "Zoé's phone", "device": "phone"}, answer)
        code = test.wait(60); need("Android test", code == 0 and "OK (1 test)" in (td / "test.log").read_text(), (td / "test.log").read_text())
        host.stop()
        return {"ok": True, "android": ["hello", "send", "refused", "cancelled", "receive", "refuse", "cancel", "answer hello"]}
    finally:
        if test and test.poll() is None: test.kill(); test.wait()
        if host.proc: host.proc.kill(); host.proc.wait()


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--bin", required=True); p.add_argument("--mb", type=int, default=8)
    p.add_argument("--android", action="store_true"); p.add_argument("--classpath", help=argparse.SUPPRESS)
    p.add_argument("--isolated", action="store_true", help=argparse.SUPPRESS)
    a = p.parse_args(); binary = str(Path(a.bin).resolve())
    if not a.isolated:
        inner = [sys.executable, str(Path(__file__).resolve()), "--isolated", "--bin", binary, "--mb", str(a.mb), *(["--android", "--classpath", build_android()] if a.android else [])]
        r = subprocess.run(["unshare", "-rnm", "--kill-child", "sh", "-c", SETUP, "sh", *inner], capture_output=True, text=True, timeout=110)
        print(r.stdout.strip() or json.dumps({"error": r.stderr[-300:]})); return r.returncode
    with tempfile.TemporaryDirectory(prefix="nearby-e2e-", ignore_cleanup_errors=True) as td:
        print(json.dumps(android(binary, Path(td), a.mb, a.classpath) if a.android else scenario(binary, Path(td), a.mb)))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as e:
        print(json.dumps({"error": f"{type(e).__name__}: {e}"})); sys.exit(1)
