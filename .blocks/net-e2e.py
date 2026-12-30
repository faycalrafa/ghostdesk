#!/usr/bin/env python3
"""
name: net-e2e
summary: Run built hosts behind two home routers, with a fake DHT, STUN and relays (net-fakes) as their Internet, and check being reached over it: `find` (search by name and code, friend request, chat, a 2 MiB file), `code` (found by a pasted code whose addresses are wrong), `relay` (both routers give another port to each destination: only messages, once, and a call says `noway`), `node` (the same with a node on the Internet: chat, file and call pass), `off` (with the switch off no packet goes there). `--android` instead checks NearbyInteropTest.internet against one host: the host finds the phone and becomes its friend, then the phone finds the host; before all of it the phone finds the host by its pasted code with wrong addresses.
params: --bin PATH (required; built with -DGHOSTDESK_TEST_HOOKS=ON), --stories a,b (default all five), --log-dir DIR (keep the hosts' logs), --android (needs JAVA_HOME)
effects: read, exec; own user, network and mount namespaces and temporary folders, away from the installed GhostDesk; nothing reaches the real Internet; --android also writes android/app/build; exits 77 when namespaces are not allowed
example: python3 .blocks/net-e2e.py --bin linux/build-hooks/ghostdesk-cli
"""
import argparse, base64, importlib.util, json, os, shutil, subprocess, sys, tempfile, threading, time, zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
_spec = importlib.util.spec_from_file_location("reach_e2e", HERE / "reach-e2e.py")
reach = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(reach)
e2e, Net, chat, reach_net = reach.e2e, reach.Net, reach.nearby_e2e_chat, reach.reach_net

DEADLINE = 280
FAKES = "203.0.113.10"


class World:
    """The Internet of one story: a segment with the fakes, and homes behind routers."""

    def __init__(self, net, symmetric=False):
        self.net, self.symmetric, self.proc, self.homes = net, symmetric, None, 0
        net.switch("wan"); net.link("fakes", f"{FAKES}/24", "wan", "out0")
        folder = net.folder / net.story
        cert, key = folder / "relay.pem", folder / "relay.key"
        subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-days", "2", "-nodes",
                        "-subj", "/CN=relay", "-addext", f"subjectAltName=IP:{FAKES}", "-keyout", str(key), "-out", str(cert)], check=True, capture_output=True)
        self.cert = cert
        self.proc = subprocess.Popen(["nsenter", f"--net=/run/netns/{net.story}-fakes", sys.executable, "-I", str(HERE / "net-fakes.py"),
                                      "--host", FAKES, "--cert", str(cert), "--key", str(key)], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.ports = json.loads(self.proc.stdout.readline())

    def env(self, host):
        host.env["SSL_CERT_FILE"] = str(self.cert)
        host.env["GHOSTDESK_TEST_NET"] = f"dht={','.join(self.ports['dht'])};stun={','.join(self.ports['stun'])}"

    def home(self, name):
        """A host behind a router of its own, which lets nothing new in."""
        self.homes += 1
        n, router, inner = self.homes, f"router-{name}", f"s-{name}"
        self.net.switch(inner)
        self.net.link(router, f"203.0.113.{n + 1}/24", "wan", "out0")
        self.net.link(router, f"192.168.{n}.1/24", inner, "in0")
        self.net.link(name, f"192.168.{n}.2/24", inner, "lan0")
        self.net.route(name, f"192.168.{n}.1")
        self.net.forward(router)
        how = "masquerade fully-random" if self.symmetric else "masquerade"
        self.net.run(router, "nft", "-f", "-", typed=f'table ip nat {{\n chain post {{\n  type nat hook postrouting priority 100;\n  oifname "out0" {how}\n }}\n}}\n'
                     'table ip guard {\n chain in {\n  type filter hook input priority 0;\n  iifname "out0" ct state new drop\n }\n'
                     ' chain sent {\n  type filter hook forward priority 0;\n  ip daddr 203.0.113.0/24 counter\n }\n}\n')
        host = self.net.host(name)
        host.bin = getattr(self, "old", {}).get(name, host.bin)  # an older build in its place
        self.env(host)
        return host

    def public(self, name):
        self.net.link(name, "203.0.113.50/24", "wan", "lan0")
        host = self.net.host(name)
        self.env(host)
        return host

    def sent(self, name):
        text = self.net.run(f"router-{name}", "nft", "list", "chain", "ip", "guard", "sent")
        return int(text.split("counter packets ")[1].split()[0])

    def close(self):
        if self.proc: self.proc.kill(); self.proc.wait()


def account(host, user):
    host.start()
    e2e.wait("identity", lambda: host.state().get("code"))
    r = host.run("account", "set", user, typed=e2e.SECRET + "\n"); e2e.need("account", r[0] == 0, r)


def hub(host): return chat.Hub(e2e, host)


def internet(host, world, on=True):
    hub(host).post("net/set", on=on, relays=world.ports["relays"])


def net_state(host): return hub(host).state()["services"]["net"]


def ready(host):
    def look():
        s = net_state(host)
        return s["state"] == "ready" and s["relays"] > 0 and s["dht"]
    e2e.wait(f"{host.home.name} is ready", look, 30)


def friends_first(world, *hosts):
    """A short time on one network, to become friends; then each is at home alone."""
    net = world.net
    net.switch("s-party")
    for i, h in enumerate(hosts): net.link(h.home.name, f"10.9.0.{i + 2}/24", "s-party", "lan1")
    for h in hosts: h.start()
    for i, a in enumerate(hosts):
        for b in hosts[i + 1:]: reach.befriend(a, b)
    for h in hosts: h.stop()
    for h in hosts: net.run(h.home.name, "ip", "link", "del", "lan1")


def find(net, world):
    """Two homes that never met: a search, a friend request, chat and a file."""
    a, b = world.home("alice"), world.home("bob")
    account(a, "alice"); account(b, "bob")
    internet(a, world); internet(b, world)
    ready(a); ready(b)
    time.sleep(7)  # the records are published 5 s after the start
    code, text = a.run("nearby", "find", "Bob", b.state()["code"])
    e2e.need("find", code == 0 and "Found: bob" in text, text)
    pc, far = hub(a), hub(b)
    friend = e2e.wait("listed", lambda: pc.device("bob"), 20)
    e2e.need("the way", friend["route"] in ("", "internet") and friend["relation"] == "stranger", friend)
    pc.post("friend", id=friend["id"], op="ask")
    ask = e2e.wait("asked", lambda: next(iter(far.state().get("asked", [])), None), 20)
    far.post("friend", key=ask["key"], op="accept")
    e2e.wait("friends", lambda: (pc.device("bob") or {}).get("relation") == "friend", 20)
    pc.post("chat/send", id=friend["id"], text="over the internet")
    reach.heard(far, "alice", "over the internet", 30)
    far.post("chat/send", id=e2e.wait("thread", lambda: far.thread("alice"))["id"], text="and back")
    reach.heard(pc, "bob", "and back", 30)
    reach.send_file(net, a, b, "bob")
    code, text = a.run("nearby", "find", "nobody", "0123456789abcdef")
    e2e.need("nobody", code == 1 and "Nobody was found under this name and code." in text, text)


def code(net, world):
    """Two homes that never met, and a code whose addresses are wrong: the search finds them by it."""
    a, b = world.home("alice"), world.home("bob")
    account(a, "alice"); account(b, "bob")
    internet(a, world); internet(b, world)
    ready(a); ready(b)
    time.sleep(7)  # the records are published 5 s after the start
    r = b.run("code")
    text = next(line.split()[-1] for line in r[1].splitlines() if line.startswith("Your code:"))
    wrong = wrong_addresses(text)
    r = a.run("nearby", "add", "\n ".join(wrong[i:i + 40] for i in range(0, len(wrong), 40)))
    e2e.need("add", r[0] == 0 and "Found:" in r[1], r)
    pc = hub(a)
    e2e.need("listed", e2e.wait("listed", lambda: pc.device("bob"), 20)["relation"] == "stranger")
    r = b.run("nearby", "add", text)
    e2e.need("own", r[0] == 1 and "This is your own code." in r[1], r)


def wrong_addresses(text):
    """The same code (R13) with every address replaced by ones where nothing is."""
    data = bytearray(base64.urlsafe_b64decode(text.split("me/")[1] + "=="))[:-4]
    at = 21 + 1 + data[21]
    at += 1 + data[at]
    for i in range(data[at]):
        data[at + 1 + 6 * i:at + 7 + 6 * i] = bytes([10, 250, 250, i + 1, 9, 9])
    return "lightsout://me/" + base64.urlsafe_b64encode(bytes(data) + zlib.crc32(data).to_bytes(4, "big")).decode().rstrip("=")


def relay(net, world):
    """Routers that no packet gets through: only messages go, through a relay."""
    a, b = world.home("alice"), world.home("bob")
    account(a, "alice"); account(b, "bob"); a.stop(); b.stop()
    friends_first(world, a, b)
    a.start(); b.start()
    internet(a, world); internet(b, world)
    ready(a); ready(b)
    pc, far = hub(a), hub(b)
    e2e.need("alone", not any(d["online"] for d in pc.state()["devices"]), pc.state()["devices"])
    thread = e2e.wait("thread", lambda: pc.thread("bob"))
    pc.post("chat/send", id=thread["id"], text="through a relay")
    reach.heard(far, "alice", "through a relay", 70)
    e2e.wait("delivered", lambda: reach.state_of(pc, "bob", "through a relay") in (["delivered"], ["seen"]), 40)
    time.sleep(3)
    e2e.need("once", len(far.said("alice", "through a relay")) == 1, far.messages("alice"))
    pc.post("call/start", contact=thread["id"])
    seen = pc.state()["services"]["call"]
    e2e.need("looking", seen["state"] == "ringing_out" and seen["looking"] and len(seen["ice"]) == 2, seen)
    done = e2e.wait("the call ends", lambda: (lambda c: c if c["state"] == "idle" else None)(pc.state()["services"]["call"]), 25)
    e2e.need("noway", done["why"] == "noway", done)


def node(net, world):
    """The same routers, and a friend's computer on the Internet that is a node: all of it goes."""
    a, b, m = world.home("alice"), world.home("bob"), world.public("carol")
    for h, user in ((a, "alice"), (b, "bob"), (m, "carol")):
        account(h, user); h.stop()
    friends_first(world, a, b, m)
    m.start(); reach.node_on(m); internet(m, world); ready(m)
    time.sleep(7)
    a.start(); b.start()
    internet(a, world); internet(b, world)
    pc, far = hub(a), hub(b)

    def through():
        d = pc.device("bob")
        return d if d and d["online"] and d["through"] == "carol" else None
    e2e.wait("second through the node", through, 80)
    thread = e2e.wait("thread", lambda: pc.thread("bob"))
    pc.post("chat/send", id=thread["id"], text="through the node")
    reach.heard(far, "alice", "through the node", 30)
    e2e.wait("alice back through the node", lambda: (far.device("alice") or {}).get("through") == "carol", 80)
    reach.send_file(net, b, a, "alice")
    pc.post("call/start", contact=thread["id"])
    done = e2e.wait("the call ends", lambda: (lambda c: c if c["state"] == "idle" else None)(pc.state()["services"]["call"]), 30)
    e2e.need("it reached the other side", done["why"] not in ("noway", "connection", ""), done)


def off(net, world):
    """The switch off sends nothing; on sends; off again is quiet at once."""
    a = world.home("alice")
    (a.config / "internet.json").write_text('{"on":false}')
    account(a, "alice")
    time.sleep(8)
    e2e.need("state", net_state(a)["state"] == "off" and not net_state(a)["on"], net_state(a))
    e2e.need("off sends nothing", world.sent("alice") == 0, world.sent("alice"))
    internet(a, world)
    ready(a)
    e2e.need("the counter counts", world.sent("alice") > 0)
    internet(a, world, on=False)
    time.sleep(1)
    before = world.sent("alice")
    time.sleep(8)
    # What the routers still pass is the end of the relay connections, within the first second.
    e2e.need("off again", world.sent("alice") == before, (before, world.sent("alice")))
    a.stop(); a.start()
    time.sleep(6)
    e2e.need("off after a restart", world.sent("alice") == before, (before, world.sent("alice")))


def android(args, net, world):
    """The Linux side of NearbyInteropTest.internet, step by step. The phone's code runs beside the host."""
    a, folder = world.public("pc"), net.folder / net.story / "phone-test"
    account(a, "alice"); internet(a, world); ready(a)
    pc, code = hub(a), a.state()["code"].replace("-", "").lower()
    folder.mkdir()
    (folder / "host").write_text(f"{code} alice")
    (folder / "servers").write_text(f"dht={','.join(world.ports['dht'])};stun={','.join(world.ports['stun'])}\n{','.join(world.ports['relays'])}")
    java = Path(os.environ["JAVA_HOME"], "bin")
    store = folder / "trust.p12"
    subprocess.run([java / "keytool", "-importcert", "-noprompt", "-alias", "relay", "-file", world.cert, "-keystore", store, "-storetype", "PKCS12", "-storepass", "changeit"], check=True, capture_output=True)
    time.sleep(7)  # the host's record is published 5 s after the start
    log = open(folder / "test.log", "w+")
    test = subprocess.Popen(["nsenter", f"--net=/run/netns/{net.story}-pc", str(java / "java"), f"-Djava.library.path={args.lib}", f"-Djavax.net.ssl.trustStore={store}",
                             "-Djavax.net.ssl.trustStorePassword=changeit", "-cp", args.classpath, "org.junit.runner.JUnitCore", "com.ghostdesk.android.NearbyInteropTest"],
                            env={**os.environ, "GHOSTDESK_NET_INTEROP": str(folder)}, stdout=log, stderr=log)

    def step(what, look, timeout=60):
        def check():
            if test.poll() not in (None, 0):
                log.seek(0); raise RuntimeError(f"the Android test failed at '{what}': " + " | ".join(x for x in log.read().splitlines() if "Error" in x or "Exception" in x)[:600])
            return look()
        return e2e.wait(what, check, timeout)
    try:
        step("the phone is ready", (folder / "phone").exists)
        time.sleep(8)  # its record, too
        r = a.run("code")
        text = next(line.split()[-1] for line in r[1].splitlines() if line.startswith("Your code:"))
        (folder / "code.tmp").write_text(wrong_addresses(text))
        (folder / "code.tmp").rename(folder / "code")
        step("the phone finds the host by its code", (folder / "coded").exists)
        time.sleep(8)  # its record, after it was off and on
        _, phone_code, user = (folder / "phone").read_text().split()
        r = a.run("nearby", "find", user, phone_code)
        e2e.need("the host finds the phone", r[0] == 0 and "Found:" in r[1], r)
        name = "Zoé's phone"
        phone = step("the phone is listed", lambda: pc.device(name))
        pc.post("friend", id=phone["id"], op="ask")
        step("friends", lambda: (pc.device(name) or {}).get("relation") == "friend" and (folder / "friends").exists())
        (folder / "seen").touch()
        step("the phone is off", (folder / "off").exists)
        step("the host lost it", lambda: not (pc.device(name) or {}).get("online"))
        (folder / "gone").touch()
        step("the phone finds the host", (folder / "found").exists)
        e2e.need("the Android test", test.wait(30) == 0, "it did not end well")
    finally:
        if test.poll() is None: test.kill(); test.wait()


STORIES = {"find": (find, False), "code": (code, False), "relay": (relay, True), "node": (node, True), "off": (off, False)}


def inside(args):
    names, results, nets = ["android"] if args.android else args.stories.split(","), {}, []
    folder = Path(tempfile.mkdtemp(prefix="net-e2e-"))

    def story(name):
        t = time.monotonic()
        net, world = Net(name, args.bin, folder), None
        (folder / name).mkdir()
        nets.append(net)
        try:
            run, symmetric = (lambda n, w: android(args, n, w), False) if args.android else STORIES[name]
            world = World(net, symmetric)
            run(net, world)
            out = {"ok": True}
        except Exception as error:
            out = {"ok": False, "why": str(error)[:200] + str(error)[-100:]}
        out["seconds"] = round(time.monotonic() - t, 1)
        net.close()
        if world: world.close()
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
        for log in folder.glob("*/phone-test/test.log"):
            shutil.copy(log, Path(args.log_dir) / f"{log.parts[-3]}-phone.log")
    ok = all(results[n]["ok"] for n in names)
    print(json.dumps({"ok": ok, "stories": {n: results[n] for n in names}}), flush=True)
    shutil.rmtree(folder, ignore_errors=True)
    os._exit(0 if ok else 1)  # a story that hangs must not hold the run


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--bin", required=True); p.add_argument("--stories", default="find,code,relay,node,off"); p.add_argument("--log-dir")
    p.add_argument("--inside", action="store_true", help=argparse.SUPPRESS)
    p.add_argument("--android", action="store_true"); p.add_argument("--classpath", help=argparse.SUPPRESS); p.add_argument("--lib", help=argparse.SUPPRESS)
    args = p.parse_args()
    args.bin = str(Path(args.bin).resolve())
    if not Path(args.bin).is_file() or set(args.stories.split(",")) - set(STORIES):
        print(json.dumps({"error": "no such binary or story"})); return 2
    if args.inside: inside(args)
    space = ["unshare", "-nm"] if os.geteuid() == 0 else ["unshare", "-rnm"]
    try:
        allowed = subprocess.run([*space, "sh", "-c", "mount -t tmpfs tmpfs /run && ip netns add probe"], capture_output=True).returncode == 0
    except OSError: allowed = False
    if not allowed:
        print(json.dumps({"ok": False, "skipped": "namespaces are not allowed here"})); return 77
    again = [sys.executable, str(Path(__file__).resolve()), *sys.argv[1:], "--inside"]
    if args.android:  # built outside: Gradle's locks do not work across networks
        lib = HERE.parent / "android/app/build/lo-host"
        try:
            subprocess.run(["cmake", "-S", str(HERE.parent / "android/app/src/main/cpp"), "-B", str(lib)], check=True, capture_output=True)
            subprocess.run(["cmake", "--build", str(lib), "-j8"], check=True, capture_output=True)
            again += ["--lib", str(lib), "--classpath", reach.e2e.build_android()]
        except (OSError, subprocess.CalledProcessError, RuntimeError) as error:
            print(json.dumps({"error": "the Android code does not build: " + str(error)[-300:]})); return 1
    os.execvp(space[0], [*space, "sh", "-c", 'mount -t tmpfs tmpfs /run && exec "$@"', "sh", *again])


if __name__ == "__main__":
    sys.exit(main())
