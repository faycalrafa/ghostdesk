#!/usr/bin/env python3
"""
name: nearby-e2e
summary: Run two built hosts in an isolated network and check nearby sharing through the command line: discovery, send, accept, refuse, disguised names, pairing by number and passkey, direct files, removal, who may ask, the announced name, access rules, and a host whose device key is damaged.
params: --bin PATH (required), --mb N (size of the sent file, default 8), --android (instead run the Android code of NearbyInteropTest against one host; needs JAVA_HOME)
effects: read, exec; everything runs in its own network and temporary folders, away from the installed GhostDesk and the desktop session; --android also writes android/app/build
example: python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli --android
"""
import argparse, hashlib, http.client, json, os, pty, socket, ssl, struct, subprocess, sys, tempfile, termios, time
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

    def run(self, *args, typed=""):
        r = subprocess.run(self.argv(*args), env=self.env, input=typed, capture_output=True, text=True, timeout=20)
        return r.returncode, r.stdout + r.stderr

    def spawn(self, *args): return subprocess.Popen(self.argv(*args), env=self.env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)

    def state(self):
        code, text = self.run("nearby", "--json")
        return json.loads(text) if code == 0 else {"devices": [], "transfers": []}

    def on_terminal(self, *args, lines):
        """Answers each prompt on a terminal. Returns the exit code and all that was on screen."""
        ours, theirs = pty.openpty()
        proc = subprocess.Popen(self.argv(*args), env=self.env, stdin=theirs, stdout=theirs, stderr=theirs, start_new_session=True)
        os.set_blocking(ours, False); seen = b""

        def screen():
            nonlocal seen
            try:
                while chunk := os.read(ours, 4096): seen += chunk
            except BlockingIOError: pass
            return seen.decode()

        try:
            for i, line in enumerate(lines, 1):
                wait("prompt", lambda: screen().count(": ") == i); need("hidden input", not termios.tcgetattr(theirs)[3] & termios.ECHO)
                os.write(ours, line.encode() + b"\n")
            code = proc.wait(20); need("echo is back", termios.tcgetattr(theirs)[3] & termios.ECHO)
            return code, screen()
        finally:
            if proc.poll() is None: proc.kill(); proc.wait()
            os.close(ours); os.close(theirs)

    def comparing(self):
        p = self.state().get("pairing"); return p if p and p["state"] == "compare" else None

    def paired(self): return [d["id"] for d in self.state().get("pairedDevices", [])]

    def notices(self): return (self.home / "notify.log").read_text() if (self.home / "notify.log").exists() else ""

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
    for action in ("pair", "pair-answer", "unpair", "who", "passkey"):
        path, body = f"/api/nearby/{action}", '{"who":"nobody","passkey":"not allowed","id":"x"}'
        got = [a.http("POST", path, direct, body)[0], a.http("POST", path, direct, body, Cookie=f"tr_auth={TOKEN}")[0], a.http("POST", path, None, body)[0],
               a.http("POST", path, None, body, key=a.key(), origin="http://evil.example")[0]]
        need(f"access to {action}", got == [401, 403, 403, 403], got)
    out = {"directNoLogin": a.http("GET", "/api/nearby", direct)[0],
           "directLoggedIn": a.http("GET", "/api/nearby", direct, Cookie=f"tr_auth={TOKEN}")[0],
           "noLocalKey": a.http("GET", "/api/nearby")[0],
           "otherOrigin": a.http("POST", "/api/nearby/visible", None, '{"visible":false}', key=a.key(), origin="http://evil.example")[0],
           "local": a.http("GET", "/api/nearby", key=a.key())[0]}
    need("access", out == {"directNoLogin": 401, "directLoggedIn": 403, "noLocalKey": 403, "otherOrigin": 403, "local": 200}, out)
    return out


def announced(ident, change):
    """What the local network is told about this device after `change`: its first new announcement."""
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as s:
        for option in (socket.SO_REUSEADDR, socket.SO_REUSEPORT): s.setsockopt(socket.SOL_SOCKET, option, 1)
        s.bind(("", 5353)); s.settimeout(0.2)
        s.setsockopt(socket.IPPROTO_IP, socket.IP_ADD_MEMBERSHIP, socket.inet_aton("224.0.0.251") + socket.inet_aton("127.0.0.1"))
        change()
        left = False  # the old announcement ends with the same texts and a lifetime of 0

        def look():
            nonlocal left
            try: packet = s.recv(9000)
            except TimeoutError: return None
            if f"id={ident}".encode() not in packet: return None
            if b"\x00\x10\x80\x01\x00\x00\x00\x00" in packet: left = True; return None
            return packet if left else None
        return wait("announcement", look)


SECRET = "correct horse é"


def pairing(a, b, td):
    """Both methods from both sides, direct files, removal and who may ask."""
    ida, idb = b.state()["devices"][0]["id"], a.state()["devices"][0]["id"]
    code_a, code_b, small, out = a.state()["code"], b.state()["code"], td / "direct.txt", {}
    small.write_text("direct")

    def compare(x, y, code, confirm):
        """x asks and answers in its terminal; y answers with `accept` or `refuse`."""
        pair = x.spawn("nearby", "pair", code); p = wait("number", y.comparing); mine = wait("number of the asker", x.comparing)
        need("same number", p["number"] == mine["number"] and len(p["number"]) == 7 and p["incoming"] and not mine["incoming"], (p, mine))
        text = y.run("nearby")[1]
        need("number in the list", f"  {p['id']}  Pair with a nearby device?\n    Number {p['number']} · Code {p['code']} · \"" in text, text)
        wait("number in a notification", lambda: f"|--|Pair with a nearby device?|Number {p['number']} · Code {p['code']} · \"" in y.notices())
        time.sleep(0.6)  # the asker looks every 300 ms
        if confirm:
            pair.stdin.write("y\n"); pair.stdin.flush(); wait("first confirmation", lambda: x.state()["pairing"]["state"] == "confirmed")
            need("not paired by one side", not x.paired() and not y.paired())
        r = y.run("nearby", "accept" if confirm else "refuse", p["id"]); need("answer", r[0] == 0, r)
        text = pair.communicate(timeout=20)[0]
        need("asker", mine["number"] in text and pair.returncode == (0 if confirm else 1) and ("is now paired" if confirm else "Pairing was refused.") in text, text)

    def direct(x, y, code):
        y_down = y.down / small.name; y_down.unlink(missing_ok=True)
        r = x.run("send", "--to", code, small); need("direct file", r[0] == 0 and y_down.read_text() == "direct", r); y_down.unlink()

    def asks(x, y, code):
        send = x.spawn("send", "--to", code, small); req = wait("asked again", y.waiting)
        y.run("nearby", "refuse", req["id"]); send.communicate(timeout=20)

    compare(a, b, code_b, False); need("refused", not a.paired() and not b.paired())
    for x, y, code, own in ((a, b, code_b, code_a), (b, a, code_a, code_b)):
        compare(x, y, code, True)
        need("both paired", a.paired() == [idb] and b.paired() == [ida] and a.state()["devices"][0]["paired"], (a.paired(), b.paired()))
        wait("paired notification", lambda: "|-A|remove=Remove|--|" in y.notices() and "is now paired" in y.notices())
        direct(a, b, code_b); direct(b, a, code_a)
        need("listed as paired", "Paired devices:\n  " + code in x.run("nearby")[1], x.run("nearby"))
        r = y.run("nearby", "unpair", own); need("unpair", r[0] == 0 and "no longer paired" in r[1] and not y.paired(), r)
        asks(x, y, code); need("one side removed", len(x.paired()) == 1)
        need("unpair both", x.run("nearby", "unpair", code)[0] == 0 and not x.paired())
    r = a.run("nearby", "unpair", code_b); need("not paired", r[0] == 1 and "No paired device" in r[1], r)

    r = a.run("nearby", "pair", code_b, "--passkey", typed=SECRET + "\n"); need("no passkey", r[0] == 1 and "has no passkey" in r[1], r)
    code, text = b.on_terminal("nearby", "passkey", "set", lines=[SECRET, SECRET + "x"]); need("typed differently", code == 1 and "differ" in text and not b.state()["passkey"], text)
    code, text = b.on_terminal("nearby", "passkey", "set", lines=[SECRET, SECRET]); need("passkey set", code == 0 and SECRET not in text and b.state()["passkey"], text)
    r = a.run("nearby", "passkey", "set", typed="short\n"); need("short passkey", r[0] == 1 and "6 to 64" in r[1] and not a.state()["passkey"], r)
    r = a.run("nearby", "passkey", "set", typed=SECRET + "\n"); need("passkey from a pipe", r[0] == 0, r)
    r = a.run("nearby", "passkey", "set", typed="123456\n"); need("easy passkey", r[0] == 1 and "too easy to guess" in r[1], r)
    # Two refusals and a wrong passkey would block the address of a. A new start forgets them.
    b.stop(); b.start(); wait("found after a new start", lambda: a.state()["devices"] and b.state()["devices"])
    r = a.run("nearby", "pair", code_b, "--passkey", typed="wrong horse\n"); need("wrong passkey", r[0] == 1 and "not the passkey" in r[1] and not b.paired(), r)
    for x, y, code, own in ((a, b, code_b, code_a), (b, a, code_a, code_b)):
        r = x.run("nearby", "pair", code, "--passkey", typed=SECRET + "\n"); need("passkey", r[0] == 0 and "is now paired" in r[1], r)
        need("both paired by passkey", a.paired() == [idb] and b.paired() == [ida]); direct(x, y, code)
        for h, other in ((x, code), (y, own)):
            r = h.run("nearby", "unpair", other); need("removal hint", r[0] == 0 and "It can pair again with your passkey." in r[1], r)
    r = a.run("nearby", "passkey", "remove"); need("passkey removed", r[0] == 0 and not a.state()["passkey"], r)

    host = a.state()["name"]
    packet = announced(idb, lambda: need("who", b.run("nearby", "who", "paired")[0] == 0))
    need("announced without a name", b"\x0ename=GhostDesk" in packet and host.encode().lower() not in packet.lower(), packet)
    wait("listed without a name", lambda: [d["name"] for d in a.state()["devices"]] == ["GhostDesk"])
    r = a.run("send", "--to", code_b, small); need("stranger", r[0] == 1 and not b.waiting(), r)
    r = a.run("nearby", "pair", code_b); need("stranger pairs", r[0] == 1 and "does not accept" in r[1], r)
    b.run("nearby", "who", "everyone"); wait("named again", lambda: [d["name"] for d in a.state()["devices"]] == [host])
    r = a.run("nearby", "pair", code_b, "--passkey", typed=SECRET + "\n"); need("pair again", r[0] == 0, r)
    announced(idb, lambda: b.run("nearby", "who", "paired")); time.sleep(0.5)
    need("stored name", [d["name"] for d in a.state()["devices"]] == [host], a.state()["devices"]); direct(a, b, code_b)
    need("who is shown", "visible to paired devices only" in b.run("nearby")[1])
    b.stop(); b.start(); need("still paired", b.paired() == [ida] and b.state()["who"] == "paired" and b.state()["passkey"])
    wait("found again", lambda: a.state()["devices"]); direct(a, b, code_b)
    b.run("nearby", "who", "everyone"); b.run("nearby", "unpair", code_a); a.run("nearby", "unpair", code_b); b.run("nearby", "passkey", "remove")
    wait("named at the end", lambda: [d["name"] for d in a.state()["devices"]] == [host])
    for h in (a, b):
        kept = (h.home / "host.log").read_text() + h.notices() + "".join(p.read_text() for p in h.config.iterdir() if p.is_file())
        need("passkey is nowhere", "horse" not in kept)
    return ["number", "passkey", "direct", "removal", "who", "anonymous announcement"]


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

        b.stop(); b.start(); wait("found after a restart", lambda: a.state()["devices"] and b.state()["devices"])  # forgets refusals, which pause requests
        out["pairing"] = pairing(a, b, td)
        (td / "link").symlink_to(small)
        for args in (("send", "--to", dev["name"], td / "link"), ("send", "--to", dev["name"], td), ("send", "--to", "nobody", small)):
            code, text = a.run(*args); need("rejected", code == 1 and text.strip(), args)
        for cmd in ("send", "nearby"):
            code, text = a.run(cmd, "x", "--help"); need("help", code == 0 and text.startswith("Usage:"), text)

        need("off", b.run("nearby", "off")[0] == 0)
        wait("hidden", lambda: not a.state()["devices"]); wait("closed port", lambda: b.share_ports() == [])
        need("saved", json.loads((b.config / "nearby.json").read_text()) == {"visible": False, "who": "nobody"})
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


def android_pairing(host, td, step, seen, ident):
    """Pairing between the Android code and the host, by both methods and from both sides."""
    small = td / "direct.txt"; small.write_text("direct")
    told = lambda what: step(what, lambda: (td / what).exists() and ((td / what).read_text() or True))
    run = lambda what, code, text, *args, typed="": (lambda r: need(what, r[0] == code and text in r[1], r))(host.run(*args, typed=typed))

    def number(n, incoming):
        p = step("number", host.comparing); need("same number", told(f"number {n}") == p["number"] and p["incoming"] == incoming and p["type"] == "phone", p)
        return p

    def paired(): step("paired", lambda: host.paired() == [ident])

    def removed(n):
        run("unpair", 0, "no longer paired", "nearby", "unpair", code); (td / f"removed {n}").touch()

    seen(); code = step("listed", lambda: host.state()["devices"])[0]["code"]
    run("accept", 0, "", "nearby", "accept", number(1, True)["id"]); paired()
    told("sent 1"); need("direct file", (host.down / "direct from phone.txt").stat().st_size == 9)
    run("direct to Android", 0, "Sent.", "send", "--to", code, small); removed(1)

    told("ready 2"); seen(); pair = host.spawn("nearby", "pair", code); number(2, False); time.sleep(0.6)  # it looks every 300 ms
    text = pair.communicate("y\n", timeout=20)[0]; need("host asks", pair.returncode == 0 and "is now paired" in text, text); paired(); removed(2)

    told("ready 3"); seen()
    run("wrong passkey", 1, "not the passkey", "nearby", "pair", code, "--passkey", typed="wrong horse\n"); need("not paired", not host.paired())
    run("host types the passkey", 0, "is now paired", "nearby", "pair", code, "--passkey", typed=SECRET + "\n"); paired()
    run("set passkey", 0, "", "nearby", "passkey", "set", typed=SECRET + "\n"); run("unpair", 0, "It can pair again with your passkey.", "nearby", "unpair", code)
    # Two offers were not accepted, so a wrong passkey would block the phone's address. A new start forgets them.
    host.stop(); host.start(); (td / "removed 3").touch()

    told("paired 4"); paired(); run("who", 0, "", "nearby", "who", "paired"); (td / "paired only").touch()
    told("sent 4"); removed(4)
    return ["number both ways", "passkey both ways", "direct both ways", "removal", "paired devices only"]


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
        paired = android_pairing(host, td, step, lambda: announce(ident, int(port)), ident)
        code = test.wait(60); need("Android test", code == 0 and "OK (1 test)" in (td / "test.log").read_text(), (td / "test.log").read_text())
        host.stop()
        return {"ok": True, "android": ["hello", "send", "refused", "cancelled", "receive", "refuse", "cancel", "answer hello", *paired]}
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
