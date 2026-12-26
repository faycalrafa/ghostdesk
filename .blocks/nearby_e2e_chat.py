#!/usr/bin/env python3
"""
name: nearby_e2e_chat
summary: Part of nearby-e2e (imported by it, not run alone): the chat story through the hub routes of three hosts, two of them one person's.
params: none; `nearby-e2e.py --chat` calls scenario()
effects: exec; the hosts and files live in the folder that nearby-e2e gives
example: python3 .blocks/nearby-e2e.py --bin linux/build-headless/ghostdesk-cli --chat
"""
import hashlib, json, os, time

SMALL = 1 << 20  # MEDIA_SMALL: up to here a file arrives by itself


class Hub:
    """One host, spoken to as its own page speaks to it."""

    def __init__(self, e, host):
        self.e, self.h = e, host

    def state(self):
        code, text = self.h.http("GET", "/api/hub/state", key=self.h.key())
        return json.loads(text) if code == 200 else {"devices": [], "prompts": [], "services": {"chat": {"threads": []}}}

    def post(self, route, **body):
        code, text = self.h.http("POST", f"/api/hub/{route}", body=json.dumps(body), key=self.h.key(), origin=f"http://127.0.0.1:{self.h.port}")
        self.e.need(f"{self.h.home.name}: {route}", code == 200, (code, text))

    def threads(self):
        return self.state()["services"]["chat"]["threads"]

    def thread(self, name):
        return next((t for t in self.threads() if t["name"] == name), None)

    def device(self, name):
        return next((d for d in self.state()["devices"] if d["name"] == name), None)

    def messages(self, name):
        """Opens the conversation, which marks it read, and leaves it again."""
        t = self.thread(name)
        if not t: return []
        self.post("chat/open", id=t["id"])
        found = self.state()["services"]["chat"]["open"]["messages"]
        self.post("chat/open", id="")
        return found

    def said(self, name, text):
        return [m for m in self.messages(name) if m.get("text") == text]

    def file(self, name, file):
        return next((m for m in self.messages(name) if m.get("file", {}).get("name") == file), None)


def until(e, what, check, seconds=90):
    return e.wait(what, check, seconds)


def android(e, binary, td, classpath):
    """The computer of chatThroughTheComputer: it shows the test's two peers on the network while their files are there."""
    host = e.Host(binary, td / "alice-pc", 17682)
    host.wrap = ["unshare", "-u", "sh", "-c", 'hostname alice-pc; exec "$@"', "sh"]
    pc, test = Hub(e, host), None
    try:
        host.start(); e.wait("identity", lambda: host.state().get("code"))
        r = host.run("account", "set", "alice", typed=e.SECRET + "\n"); e.need("account", r[0] == 0, r)
        pem = (host.config / "nearby-key.pem").read_text()
        cert = e.ssl.PEM_cert_to_DER_cert(pem[pem.index("-----BEGIN CERTIFICATE"):])
        (td / "host").write_text(f"{e.identity(cert)} {host.share_ports()[0]}")
        with open(td / "test.log", "w+") as log:
            test = e.subprocess.Popen([e.Path(os.environ["JAVA_HOME"], "bin/java"), "-cp", classpath, "org.junit.runner.JUnitCore", "com.ghostdesk.android.NearbyInteropTest"],
                                      env={**os.environ, "GHOSTDESK_CHAT_INTEROP": str(td)}, stdout=log, stderr=log, stdin=e.subprocess.DEVNULL)
        names, end = {"phone": "Zoé's phone", "bob": "bob"}, time.monotonic() + 200
        while test.poll() is None and time.monotonic() < end:
            for who, name in names.items():
                off = td / f"{who}.off"
                if off.exists():
                    ident, port = off.read_text().split()
                    e.announce(ident, int(port), name=name, ttl=0)
                    off.unlink(); (td / f"{who}.gone").touch()
                elif (td / who).exists():
                    try: ident, port = (td / who).read_text().split()
                    except FileNotFoundError: continue  # just turned off
                    e.announce(ident, int(port), name=name)
            for p in pc.state()["prompts"]:
                if p["service"] == "chat": pc.post("prompt", id=p["id"], accept=True)
            time.sleep(0.5)
        said = (td / "test.log").read_text()
        if test.poll() != 0 or "OK (2 tests)" not in said:
            raise RuntimeError(f"Android chat test: {said[:900]}")
        e.need("the computer has the chat", [t["name"] for t in pc.threads()] == ["bob"], pc.threads())
        texts = [m.get("text") for m in pc.messages("bob")]
        e.need("the computer's history", texts == ["hello from the phone", "while you were away", "answer from Bob"], texts)
        host.stop()
        return ["phone pairs", "held and passed on with a photo", "answer while the phone is off"]
    finally:
        if test and test.poll() is None: test.kill(); test.wait()
        if host.proc: host.proc.kill(); host.proc.wait()


def scenario(e, binary, td):
    """`e`: the nearby-e2e module, for Host, wait and need."""
    hosts = {}
    for name, port in (("alice-pc", 17682), ("alice-laptop", 17692), ("bob-pc", 17702)):
        h = hosts[name] = e.Host(binary, td / name, port)
        # A name of its own for each: a host is called after the computer it runs on.
        h.wrap = ["unshare", "-u", "sh", "-c", f'hostname {name}; exec "$@"', "sh"]
    pc, laptop, bob = (Hub(e, h) for h in hosts.values())
    done = []

    def stop(hub): hub.h.stop()

    def start(hub): hub.h.start()

    def one(hub, name, text):
        until(e, f"{hub.h.home.name} has {text!r}", lambda: hub.said(name, text))
        time.sleep(1)
        e.need(f"{text!r} once on {hub.h.home.name}", len(hub.said(name, text)) == 1, hub.messages(name))

    try:
        for h in hosts.values(): h.start()
        for h in (hosts["alice-pc"], hosts["alice-laptop"]):
            r = h.run("account", "set", "alice", typed=e.SECRET + "\n"); e.need("account", r[0] == 0, r)
        until(e, "Alice's hosts paired", lambda: hosts["alice-pc"].paired() and hosts["alice-laptop"].paired())

        friend = until(e, "Bob is found", lambda: pc.device("bob-pc"))
        pc.post("friend", id=friend["id"], op="ask")
        ask = until(e, "Bob is asked", lambda: next((p for p in bob.state()["prompts"] if p["service"] == "friend"), None))
        bob.post("prompt", id=ask["id"], accept=True)
        until(e, "friends", lambda: (pc.device("bob-pc") or {}).get("relation") == "friend")
        e.need("friend of alice-pc only", laptop.device("bob-pc")["relation"] == "stranger", laptop.device("bob-pc"))

        pc.post("chat/send", id=friend["id"], text="hello from the pc")
        until(e, "Bob hears", lambda: bob.thread("alice"))
        one(bob, "alice", "hello from the pc")
        until(e, "the laptop has the chat", lambda: laptop.thread("bob-pc"))
        one(laptop, "bob-pc", "hello from the pc")
        done.append("friend and history")

        stop(bob)
        laptop.post("chat/send", id=laptop.thread("bob-pc")["id"], text="while you were away")
        until(e, "held", lambda: any(m.get("held") and m["state"] == "waiting" for m in laptop.said("bob-pc", "while you were away")))
        stop(laptop)
        start(bob)
        until(e, "Bob gets it from the pc", lambda: ((bob.thread("alice") or {}).get("last") or {}).get("text") == "while you were away")
        start(laptop)
        until(e, "delivered", lambda: [m["state"] for m in laptop.said("bob-pc", "while you were away")] in (["delivered"], ["seen"]))
        one(bob, "alice", "while you were away")
        done.append("held and passed on")

        stop(laptop)
        bob.post("chat/send", id=bob.thread("alice")["id"], text="answer from bob")
        one(pc, "bob-pc", "answer from bob")
        start(laptop)
        one(laptop, "bob-pc", "answer from bob")
        done.append("answer while the laptop is off")

        small, large = td / "small.bin", td / "large.bin"
        small.write_bytes(os.urandom(SMALL)); large.write_bytes(os.urandom(SMALL + 1))
        same = lambda path: (hosts["bob-pc"].down / path.name).exists() and \
            hashlib.sha256((hosts["bob-pc"].down / path.name).read_bytes()).digest() == hashlib.sha256(path.read_bytes()).digest()
        to = until(e, "the laptop reaches Bob", lambda: (laptop.thread("bob-pc") or {}).get("online") and laptop.thread("bob-pc"))["id"]

        laptop.post("chat/file", id=to, path=str(small), photo=False)
        got = until(e, "the small file by itself", lambda: (lambda m: m if m and m["file"]["here"] else None)(bob.file("alice", small.name)))
        e.need("small file has no holder", not got["file"].get("holder"), got)
        bob.post("chat/save", id=bob.thread("alice")["id"], message=got["id"])
        until(e, "saved", lambda: same(small))

        laptop.post("chat/file", id=to, path=str(large), photo=False)
        offer = until(e, "the offer", lambda: bob.file("alice", large.name))
        time.sleep(3)
        offer = bob.file("alice", large.name)
        e.need("one byte more is an offer", offer["file"].get("holder") and not offer["file"]["here"] and not (hosts["bob-pc"].down / large.name).exists(), offer)
        stop(laptop)
        fetch = lambda: bob.post("chat/fetch", id=bob.thread("alice")["id"], message=offer["id"])
        fetch(); time.sleep(5)
        e.need("not fetched while its holder is off", not bob.file("alice", large.name)["file"]["here"] and not (hosts["bob-pc"].down / large.name).exists())
        start(laptop)

        def fetched():
            if same(large): return True
            now = bob.state()["services"]["chat"].get("fetches", [])
            if not now or now[0]["state"] == "failed": fetch()
            time.sleep(1)
        until(e, "fetched from its holder", fetched)
        done.append("files")

        for hub in (pc, laptop):
            e.need("no chat between Alice's hosts", [t["name"] for t in hub.threads()] == ["bob-pc"], hub.threads())
        for h in hosts.values(): h.stop()
        return {"ok": True, "chat": done}
    finally:
        for h in hosts.values():
            if h.proc: h.proc.kill(); h.proc.wait()
