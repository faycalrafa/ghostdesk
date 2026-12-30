#!/usr/bin/env python3
"""
name: nearby-e2e
summary: Run two built hosts in an isolated network and check nearby sharing through the command line: discovery, send, accept, refuse, disguised names, pairing by account, direct files, control, removal, who may ask, the announced name, access rules, and a host whose device key is damaged. With --chat or --android, the chat (part of it in nearby_e2e_chat.py).
params: --bin PATH (required), --mb N (size of the sent file, default 8), --chat (instead the chat story over the hub routes of hosts alice-pc, alice-laptop and bob-pc), --android (instead run the Android code of NearbyInteropTest against one host; needs JAVA_HOME)
effects: read, exec; everything runs in its own network and temporary folders, away from the installed GhostDesk and the desktop session; --android also writes android/app/build
example: python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli --android
"""
import base64, argparse, hashlib, http.client, json, os, pty, socket, ssl, struct, subprocess, sys, tempfile, termios, time
from pathlib import Path

import nearby_e2e_chat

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
        self.proc, self.wrap = None, []

    def start(self):
        self.log = open(self.home / "host.log", "a+")
        self.proc = subprocess.Popen([*self.wrap, self.bin, "up", "--foreground", "--port", str(self.port), "--no-serve", "--web-dir", str(ROOT / "web")],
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

    def asking(self): return next((a for a in self.state().get("access", []) if a["incoming"] and a["state"] == "waiting"), None)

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
        found = [p for p in self.config.iterdir() if "key" in p.name and not p.name.startswith("nearby-key") and p.suffix not in (".pem", ".lock")]
        return found[0].read_text().strip() if found else ""


def access(a):
    """Who may not use the routes."""
    direct = a.port + 1
    for action in ("pair", "unpair", "who", "account", "connect", "access-answer", "access-cancel"):
        path, body = f"/api/nearby/{action}", '{"who":"nobody","user":null,"id":"x"}'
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


def secrets_of(host): return [SECRET, json.loads((host.config / "nearby-account.json").read_text())["secret"]]


def status(url, cookie=None):
    """What /api/status answers at the address of `url`, with the permission that it holds."""
    host, _, rest = url.removeprefix("http://").partition("/t/")
    address, port = host.rsplit(":", 1)
    try:
        c = http.client.HTTPConnection(address, int(port), timeout=5)
        c.request("GET", "/api/status", None, {"Cookie": f"tr_auth={cookie or rest}"}); return c.getresponse().status
    except OSError: return 0


def opened(url):
    """Opening the address leaves a cookie that holds the permission itself."""
    host, _, token = url.removeprefix("http://").partition("/t/")
    c = http.client.HTTPConnection(*host.rsplit(":", 1), timeout=5)
    c.request("GET", "/t/" + token); r = c.getresponse()
    return r.status == 302 and f"tr_auth={token};" in r.headers.get("Set-Cookie", "") and len(token) == 64


def url_of(text): return next((line for line in text.splitlines() if line.startswith("http://")), None)


def account(a, b, td):
    """One account: pairing by itself, direct files, control, removal. Then two accounts, and who may ask."""
    code_a, code_b, small = a.state()["code"], b.state()["code"], td / "direct.txt"
    ida, idb = b.state()["devices"][0]["id"], a.state()["devices"][0]["id"]
    small.write_text("direct")

    def direct(x, y, code):
        y_down = y.down / small.name; y_down.unlink(missing_ok=True)
        r = x.run("send", "--to", code, small); need("direct file", r[0] == 0 and y_down.read_text() == "direct", r); y_down.unlink()

    r = a.run("nearby", "passkey", "set"); need("command of 1.9", r[0] == 2 and "ghostdesk account set" in r[1], r)
    r = a.run("account", "set", "karim", typed="short\n"); need("short passkey", r[0] == 1 and "8 to 64" in r[1] and not a.state()["account"], r)
    r = a.run("account", "set", "karim", typed="12345678\n"); need("easy passkey", r[0] == 1 and "too easy to guess" in r[1], r)
    code, text = b.on_terminal("account", "set", "karim", lines=[SECRET, SECRET + "x"]); need("typed differently", code == 1 and "differ" in text and not b.state()["account"], text)
    code, text = b.on_terminal("account", "set", "karim", lines=[SECRET, SECRET]); need("account set", code == 0 and SECRET not in text and b.state()["account"] == {"user": "karim"}, text)
    r = a.run("account", "set", "Karim", typed=SECRET + "\n"); need("account from a pipe", r[0] == 0 and "Username: Karim" in a.run("account")[1], r)
    wait("paired without a command", lambda: a.paired() == [idb] and b.paired() == [ida], 40)
    wait("paired notification", lambda: "|-A|remove=Remove|--|" in b.notices() and "is now one of your devices" in b.notices())
    direct(a, b, code_b); direct(b, a, code_a)
    need("listed as own", "Your devices:\n  " + code_b in a.run("nearby")[1], a.run("nearby"))

    r = a.run("connect", code_b); url = url_of(r[1]); need("own computer, at once", r[0] == 0 and url and not b.asking(), r)
    need("page and API", opened(url) and status(url) == 200, url)
    sessions = json.loads(b.http("GET", "/api/status")[1])
    need("nothing is saved", sessions["direct"]["enabled"] and not sessions["direct"]["accessOnly"], sessions["direct"])
    r = a.run("nearby", "unpair", code_b); need("unpair", r[0] == 0 and "was removed" in r[1] and not a.paired(), r)
    wait("the address is shut", lambda: status(url) == 401); wait("removed there too", lambda: not b.paired())
    r = a.run("nearby", "pair", code_b); need("pair again", r[0] == 0 and "is now one of your devices" in r[1], r)
    wait("healed", lambda: a.paired() == [idb] and b.paired() == [ida])

    # Direct Network off: the port opens for the permission only, and the access token stays shut.
    need("direct off", b.http("POST", "/api/direct", body='{"enabled":false}', key=b.key(), origin=f"http://127.0.0.1:{b.port}")[0] == 200)
    r = a.run("connect", code_b); url = url_of(r[1]); need("connect while off", r[0] == 0 and url, r)
    need("permission only", status(url) == 200 and status(url, TOKEN) == 401)
    now = json.loads(b.http("GET", "/api/status")[1])["direct"]; need("still off", now["accessOnly"] and not now["enabled"], now)
    need("not saved", json.loads((b.config / "settings.json").read_text())["directNetwork"]["enabled"] is False)

    # Two accounts
    r = a.run("account", "remove"); need("removed", r[0] == 0 and not a.state()["account"] and not a.paired(), r)
    wait("unpaired there", lambda: not b.paired()); wait("shut for the old account", lambda: status(url) != 200)
    r = a.run("account", "set", "mum", typed=SECRET + " 2\n"); need("second account", r[0] == 0, r)
    wait("other username", lambda: [d["user"] for d in b.state()["devices"]] == ["mum"])
    need("listed by person", f"mum · {a.state()['name']}" in b.run("nearby")[1], b.run("nearby"))
    send = a.spawn("send", "--to", code_b, small); req = wait("asked", b.waiting)
    wait("files with a username", lambda: f"|--|mum · {a.state()['name']} wants to send 1 file|" in b.notices())
    b.run("nearby", "accept", req["id"]); send.communicate(timeout=20); need("accepted", send.returncode == 0)

    def ask(answer):
        p = a.spawn("connect", code_b); req = wait("control request", b.asking)
        need("who asks", (req["user"], req["code"]) == ("mum", a.state()["code"]), req)
        need("request in the list", f"  {req['id']}  mum · " in b.run("nearby")[1])
        wait("request with a username", lambda: f"|--|mum · {a.state()['name']} wants to control this computer|" in b.notices())
        r = b.run("nearby", answer, req["id"]); need(answer, r[0] == 0, r)
        return p, p.communicate(timeout=20)[0]

    p, text = ask("refuse"); need("control refused", p.returncode == 1 and "refused" in text and not url_of(text), text)
    p, text = ask("accept"); url = url_of(text); need("control allowed", p.returncode == 0 and url and status(url) == 200, text)
    need("strangers are never paired", not a.paired() and not b.paired())

    host = a.state()["name"]
    packet = announced(idb, lambda: need("who", b.run("nearby", "who", "paired")[0] == 0))
    need("announced without a name", b"\x0ename=Lightsout" in packet and host.encode().lower() not in packet.lower() and b"user=" not in packet, packet)
    r = a.run("connect", code_b); need("stranger", r[0] == 1 and not b.asking(), r)
    b.run("nearby", "who", "everyone"); wait("named again", lambda: [d["name"] for d in a.state()["devices"]] == [host])
    b.stop(); b.start(); need("account kept", b.state()["account"] == {"user": "karim"} and b.state()["setupDone"])
    wait("found again", lambda: a.state()["devices"] and b.state()["devices"])
    for h in (a, b):
        kept = (h.home / "host.log").read_text() + h.notices()
        need("passkey and secret are nowhere", not any(x in kept for x in secrets_of(h)) and "horse" not in kept)
    a.run("account", "remove"); b.run("account", "remove")
    return ["account", "automatic pairing", "direct", "control", "removal", "two accounts", "who", "anonymous announcement"]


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
        need("disguised name", f"{req['id']}  " in text and f"wants to send 1 file\n    Device code {req['code']} · 1 byte\n    " in text and not set(text) & set("\u2028\u202E") and "3F2A" not in text and "gpj.exe" in text, text)
        b.run("nearby", "refuse", req["id"]); send.communicate(timeout=30)

        b.stop(); b.start(); wait("found after a restart", lambda: a.state()["devices"] and b.state()["devices"])  # forgets refusals, which pause requests
        out["account"] = account(a, b, td)
        (td / "link").symlink_to(small)
        for args in (("send", "--to", dev["name"], td / "link"), ("send", "--to", dev["name"], td), ("send", "--to", "nobody", small)):
            code, text = a.run(*args); need("rejected", code == 1 and text.strip(), args)
        for cmd in ("send", "nearby"):
            code, text = a.run(cmd, "x", "--help"); need("help", code == 0 and text.startswith("Usage:"), text)

        need("off", b.run("nearby", "off")[0] == 0)
        wait("hidden", lambda: not a.state()["devices"]); wait("closed port", lambda: b.share_ports() == [])
        need("saved", json.loads((b.config / "nearby.json").read_text()) == {"visible": False, "who": "nobody", "setupDone": True})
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


def announce(ident, port, user="", name="Zoé's phone", ttl=120):
    """What a phone's discovery service would send."""
    label = lambda *labels: b"".join(bytes([len(x)]) + x.encode() for x in labels) + b"\0"
    service, me = ("_ghostdesk-share", "_tcp", "local"), f"GhostDesk {ident}"
    record = lambda owner, kind, data: owner + struct.pack(">HHIH", kind, 1, ttl, len(data)) + data
    texts = b"".join(bytes([len(x)]) + x for x in (b"v=1", f"id={ident}".encode(), f"name={name}".encode(), b"type=phone", *([f"user={user}".encode()] if user else [])))
    packet = struct.pack(">6H", 0, 0x8400, 0, 4, 0, 0) + record(label(*service), 12, label(me, *service)) \
        + record(label(me, *service), 33, struct.pack(">3H", 0, 0, port) + label("phone", "local")) \
        + record(label(me, *service), 16, texts) + record(label("phone", "local"), 1, socket.inet_aton("127.0.0.1"))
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
    """One account between the Android code and the host, asked from both sides; another passkey; a stranger."""
    small = td / "direct.txt"; small.write_text("direct")
    told = lambda what: step(what, lambda: (td / what).exists(), 45)
    tell = lambda what: (td / what).touch()
    run = lambda what, code, text, *args, typed="": (lambda r: need(what, r[0] == code and text in r[1], r))(host.run(*args, typed=typed))
    restart = lambda: (host.stop(), host.start())  # forgets refusals, which block the phone's address
    unpaired = lambda: not host.paired()
    listed = lambda: step("listed", lambda: seen() or host.state()["devices"])[0]["code"]

    restart(); run("account", 0, "", "account", "set", "karim", typed=SECRET + "\n"); code = listed(); tell("account")
    told("paired 1"); step("paired by Android", lambda: host.paired() == [ident])
    told("clip sent"); copied = host.home / "clipboard"
    step("clip from Android", lambda: copied.exists() and copied.read_text() == "from the phone")
    page = nearby_e2e_chat.Hub(sys.modules[__name__], host)
    page.post("clip/send", id=ident, type="text/plain", data=base64.b64encode(b"from the computer").decode()); told("clip got")
    told("sent 1"); need("direct file", (host.down / "direct from phone.txt").stat().st_size == 9)
    run("direct to Android", 0, "Sent.", "send", "--to", code, small)
    told("removed 1"); step("removed here too", unpaired); tell("removed there")

    # The host already tried by itself and was refused, so it waits a minute: its owner asks.
    told("allowed"); step("paired by the host", lambda: seen() or host.run("nearby", "pair", code)[0] == 0, 45)
    step("kept", lambda: host.paired() == [ident]); tell("paired there")
    told("removed 2"); step("removed again", unpaired)

    tell("go 3"); told("wrong"); need("not paired", unpaired())

    restart(); listed(); tell("go 4")
    for answer in ("accept", "refuse"):
        req = step("control request", lambda: seen() or host.asking(), 45)
        need("who asks", (req["user"], req["type"]) == ("mum", "phone"), req)
        run(answer, 0, "", "nearby", answer, req["id"])
        step("answered", lambda: (host.asking() or {}).get("id") != req["id"])

    restart(); listed(); tell("go 5")
    told("asked"); page = nearby_e2e_chat.Hub(sys.modules[__name__], host)  # friends are in the page's state only
    asked = step("friend request", lambda: seen() or page.state().get("asked"))[0]
    run("accept the friend", 0, "", "nearby", "friends", "accept", asked["code"])
    step("friends on the host", lambda: seen() or page.state().get("friends")); told("befriended")
    # Pictures, both ways: the host's is the fixture's, the phone's another one.
    face = json.loads((ROOT / "tests/fixtures/face.json").read_text())["jpeg"]
    told("face set"); page.post("face/set", data=face)
    theirs = lambda: seen() or page.state()["friends"][0].get("face")
    step("the phone's picture here", lambda: theirs() not in (None, "", hashlib.sha256(base64.b64decode(face)).hexdigest()))
    told("face got"); tell("face seen")
    return ["account both ways", "clip", "direct both ways", "control", "removal", "other passkey", "stranger allowed and refused", "friends", "face"]


def android(binary, td, mb, classpath):
    """The Linux side of NearbyInteropTest, step by step."""
    host, big, empty = Host(binary, td / "a", 17682), td / "big.bin", td / "empty"
    big.write_bytes(os.urandom(mb << 20)); empty.touch(); test = None
    subprocess.run(["ip", "addr", "add", "100.64.0.1/32", "dev", "lo"], check=True)
    # No clipboard here: a stand-in keeps what the host copies.
    (host.home / "bin" / "wl-copy").write_text('#!/bin/sh\ncat > "$HOME/clipboard"\n'); (host.home / "bin" / "wl-copy").chmod(0o755)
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
        req = step("a transfer that can go on", host.waiting, 30)  # R27: the phone cuts it in the middle and comes again
        need("accept", host.run("nearby", "accept", req["id"])[0] == 0)
        step("it goes on without a question", lambda: (host.down / "go on.bin").exists(), 40)
        need("SHA-256", hashlib.sha256((host.down / "go on.bin").read_bytes()).digest() == hashlib.sha256(big.read_bytes()).digest())
        need("one transfer", [t["state"] for t in host.state()["transfers"] if t["file"] == "go on.bin"] == ["done"] and not list(host.down.glob(".ghostdesk.part.*")))
        ident, port = step("phone", lambda: (td / "phone").exists() and (td / "phone").read_text().split())
        step("discovery", lambda: announce(ident, int(port)) or host.state()["devices"])
        for files, code, text in (((big, empty), 0, "Sent."), ((empty,), 1, "refused"), ((big,), 1, "cancelled")):
            r = host.run("send", "--to", "Zoé's phone", *files); need("send to Android", r[0] == code and text in r[1], r)
        step("hello", lambda: (td / "ask").exists())
        answer = hello(host.config / "nearby-key.pem", int(port))
        need("hello", answer == {"type": "hello", "name": "Zoé's phone", "device": "phone"}, answer)
        paired = android_pairing(host, td, step, lambda user="": announce(ident, int(port), user), ident)
        code = test.wait(90); need("Android test", code == 0 and "OK (3 tests)" in (td / "test.log").read_text(), (td / "test.log").read_text())
        host.stop()
        return {"ok": True, "android": ["hello", "send", "refused", "cancelled", "goes on", "receive", "refuse", "cancel", "answer hello", *paired]}
    finally:
        if test and test.poll() is None: test.kill(); test.wait()
        if host.proc: host.proc.kill(); host.proc.wait()


def both(binary, td, mb, classpath):
    """NearbyInteropTest against one host, once for each of its two stories."""
    (td / "chat").mkdir()
    out = android(binary, td, mb, classpath)
    subprocess.run(["ip", "addr", "del", "100.64.0.1/32", "dev", "lo"], check=True)
    return {**out, "androidChat": nearby_e2e_chat.android(sys.modules[__name__], binary, td / "chat", classpath)}


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--bin", required=True); p.add_argument("--mb", type=int, default=8)
    p.add_argument("--chat", action="store_true"); p.add_argument("--android", action="store_true"); p.add_argument("--classpath", help=argparse.SUPPRESS)
    p.add_argument("--isolated", action="store_true", help=argparse.SUPPRESS)
    a = p.parse_args(); binary = str(Path(a.bin).resolve())
    if not a.isolated:
        inner = [sys.executable, str(Path(__file__).resolve()), "--isolated", "--bin", binary, "--mb", str(a.mb), *(["--chat"] if a.chat else []), *(["--android", "--classpath", build_android()] if a.android else [])]
        r = subprocess.run(["unshare", "-rnm", "--kill-child", "sh", "-c", SETUP, "sh", *inner], capture_output=True, text=True, timeout=600)
        print(r.stdout.strip() or json.dumps({"error": r.stderr[-300:]})); return r.returncode
    with tempfile.TemporaryDirectory(prefix="nearby-e2e-", ignore_cleanup_errors=True) as td:
        out = nearby_e2e_chat.scenario(sys.modules[__name__], binary, Path(td)) if a.chat else \
            both(binary, Path(td), a.mb, a.classpath) if a.android else scenario(binary, Path(td), a.mb)
        print(json.dumps(out))
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as e:
        print(json.dumps({"error": f"{type(e).__name__}: {e}"})); sys.exit(1)
