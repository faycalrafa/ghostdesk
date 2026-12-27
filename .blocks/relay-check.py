#!/usr/bin/env python3
"""
name: relay-check
summary: Check real Nostr relays with throw-away keys and random content: a live kind 20445 and a stored kind 4455 of 45 KiB (R6). Also holds the independent BIP-340 and WebSocket code.
params: --relays host[,host], --size BYTES (default 46080), --timeout SECONDS, --write-fixture PATH (no network)
effects: network (two events per relay, random content); with --write-fixture only writes that file
example: python3 .blocks/relay-check.py
"""
import argparse, base64, hashlib, json, os, secrets, socket, ssl, struct, sys, time

RELAYS = "relay.damus.io,nos.lol,relay.primal.net,nostr.mom,offchain.pub"

# ---- BIP-340 in plain Python, independent of libsecp256k1 ----
P = 2**256 - 2**32 - 977
N = 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEBAAEDCE6AF48A03BBFD25E8CD0364141
G = (0x79BE667EF9DCBBAC55A06295CE870B07029BFCDB2DCE28D959F2815B16F81798,
     0x483ADA7726A3C4655DA4FBFC0E1108A8FD17B448A68554199C47D08FFB10D4B8)
# (secret, public key, aux, message, signature): vectors 0 and 1 of BIP-340
VECTORS = [
    ("%064x" % 3, "f9308a019258c31049344f85f89d5229b531c845836f99b08601f113bce036f9", "0" * 64, "0" * 64,
     "e907831f80848d1069a5371b402410364bdf1c5f8307b0084c55f1ce2dca8215"
     "25f66a4a85ea8b71e482a74f382d2ce5ebeee8fdb2172f477df4900d310536c0"),
    ("b7e151628aed2a6abf7158809cf4f3c762e7160f38b4da56a784d9045190cfef",
     "dff1d77f2a671c5f36183726db2341be58feae1da2deced843240f7b502ba659", "%064x" % 1,
     "243f6a8885a308d313198a2e03707344a4093822299f31d0082efa98ec4e6c89",
     "6896bd60eeae296db48a229ff71dfe071bde413e6d43f917dc8dcf8c78de3341"
     "8906d11ac976abccb20b091292bff4ea897efcb639ea871cfa95f6de339e4b0a"),
]


def add(a, b):
    if a is None or b is None:
        return a or b
    if a[0] == b[0] and a[1] != b[1]:
        return None
    if a == b:
        lam = 3 * a[0] * a[0] * pow(2 * a[1], -1, P) % P
    else:
        lam = (b[1] - a[1]) * pow(b[0] - a[0], -1, P) % P
    x = (lam * lam - a[0] - b[0]) % P
    return x, (lam * (a[0] - x) - a[1]) % P


def mul(k, point=G):
    result = None
    while k:
        if k & 1:
            result = add(result, point)
        point = add(point, point)
        k >>= 1
    return result


def tagged(tag, data):
    head = hashlib.sha256(tag.encode()).digest()
    return hashlib.sha256(head + head + data).digest()


def b32(n):
    return n.to_bytes(32, "big")


def public_key(secret):
    return b32(mul(int.from_bytes(secret, "big"))[0])


def sign(secret, message, aux):
    d = int.from_bytes(secret, "big")
    point = mul(d)
    d = d if point[1] % 2 == 0 else N - d
    t = b32(d ^ int.from_bytes(tagged("BIP0340/aux", aux), "big"))
    k = int.from_bytes(tagged("BIP0340/nonce", t + b32(point[0]) + message), "big") % N
    r = mul(k)
    k = k if r[1] % 2 == 0 else N - k
    e = int.from_bytes(tagged("BIP0340/challenge", b32(r[0]) + b32(point[0]) + message), "big") % N
    return b32(r[0]) + b32((k + e * d) % N)


def verify(pubkey, message, signature):
    x = int.from_bytes(pubkey, "big")
    y = pow((x**3 + 7) % P, (P + 1) // 4, P)
    if x >= P or y * y % P != (x**3 + 7) % P:
        return False
    point = (x, y if y % 2 == 0 else P - y)
    r, s = int.from_bytes(signature[:32], "big"), int.from_bytes(signature[32:], "big")
    if r >= P or s >= N:
        return False
    e = int.from_bytes(tagged("BIP0340/challenge", signature[:32] + pubkey + message), "big") % N
    got = add(mul(s), mul(N - e, point))
    return got is not None and got[1] % 2 == 0 and got[0] == r


def check_vectors():
    for secret, pubkey, aux, message, signature in VECTORS:
        s, m = bytes.fromhex(secret), bytes.fromhex(message)
        if public_key(s).hex() != pubkey or sign(s, m, bytes.fromhex(aux)).hex() != signature \
                or not verify(bytes.fromhex(pubkey), m, bytes.fromhex(signature)):
            raise ValueError("the BIP-340 code does not give the published vectors")


# ---- events ----
def compact(value):
    return json.dumps(value, separators=(",", ":"), ensure_ascii=False)


def event_id(event):
    return hashlib.sha256(compact([0, event["pubkey"], event["created_at"], event["kind"], event["tags"],
                                   event["content"]]).encode()).digest()


def make_event(secret, aux, kind, created, to, expiration, content):
    tags = [["p", to.hex()]] + ([["expiration", str(expiration)]] if expiration else [])
    event = {"pubkey": public_key(secret).hex(), "created_at": created, "kind": kind, "tags": tags,
             "content": base64.b64encode(content).decode()}
    digest = event_id(event)
    return {"id": digest.hex(), **event, "sig": sign(secret, digest, aux).hex()}


# ---- WebSocket frames (RFC 6455) ----
def frame(payload, opcode=1, masked=True):
    n, bit = len(payload), 0x80 if masked else 0
    head = bytes([0x80 | opcode])
    head += bytes([bit | n]) if n < 126 else (bytes([bit | 126]) + struct.pack(">H", n) if n < 65536
                                              else bytes([bit | 127]) + struct.pack(">Q", n))
    if not masked:
        return head + payload
    key = os.urandom(4)
    pad = (key * (n // 4 + 1))[:n]
    return head + key + (int.from_bytes(payload, "big") ^ int.from_bytes(pad, "big")).to_bytes(n, "big")


def take_frame(buffer):
    """One frame from a bytearray as (final, opcode, payload), or None while it is not all there."""
    if len(buffer) < 2:
        return None
    n, masked, at = buffer[1] & 127, buffer[1] & 128, 2
    if n >= 126:
        size = 2 if n == 126 else 8
        if len(buffer) < 2 + size:
            return None
        n, at = int.from_bytes(buffer[2:2 + size], "big"), 2 + size
    end = at + (4 if masked else 0) + n
    if n > 1 << 20:
        raise ValueError("frame too long")
    if len(buffer) < end:
        return None
    final, opcode = buffer[0] & 128, buffer[0] & 15
    payload = bytes(buffer[end - n:end])
    if masked:
        pad = (bytes(buffer[at:at + 4]) * (n // 4 + 1))[:n]
        payload = (int.from_bytes(payload, "big") ^ int.from_bytes(pad, "big")).to_bytes(n, "big")
    del buffer[:end]
    return bool(final), opcode, payload


class Relay:
    def __init__(self, host, timeout):
        raw = socket.create_connection((host, 443), timeout=timeout)
        self.sock = ssl.create_default_context().wrap_socket(raw, server_hostname=host)
        self.timeout, self.buffer, self.parts = timeout, bytearray(), b""
        key = base64.b64encode(os.urandom(16)).decode()
        self.sock.sendall(f"GET / HTTP/1.1\r\nHost: {host}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                          f"Sec-WebSocket-Key: {key}\r\nSec-WebSocket-Version: 13\r\n"
                          "User-Agent: nostr-check\r\n\r\n".encode())
        head = b""
        while b"\r\n\r\n" not in head:
            chunk = self.sock.recv(4096)
            if not chunk or len(head) > 65536:
                raise OSError("no WebSocket answer")
            head += chunk
        if b" 101 " not in head.split(b"\r\n", 1)[0]:
            raise OSError(head.split(b"\r\n", 1)[0].decode(errors="replace"))
        self.buffer += head.split(b"\r\n\r\n", 1)[1]

    def send(self, value):
        self.sock.sendall(frame(compact(value).encode()))

    def messages(self):
        """Messages until the time is over."""
        end = time.monotonic() + self.timeout
        while time.monotonic() < end:
            got = take_frame(self.buffer)
            if got is None:
                self.sock.settimeout(max(0.1, end - time.monotonic()))
                try:
                    chunk = self.sock.recv(65536)
                except TimeoutError:
                    return
                if not chunk:
                    return
                self.buffer += chunk
                continue
            final, opcode, payload = got
            if opcode == 9:
                self.sock.sendall(frame(payload, 10))
            elif opcode == 8:
                return
            elif opcode in (0, 1):
                self.parts += payload
                if final:
                    text, self.parts = self.parts, b""
                    yield json.loads(text)


def publish(relay, event):
    relay.send(["EVENT", event])
    for m in relay.messages():
        if m[0] == "OK" and m[1] == event["id"]:
            return bool(m[2]), str(m[3] if len(m) > 3 else "")
        if m[0] in ("NOTICE", "AUTH", "CLOSED"):
            last = f"{m[0]}: {m[-1]}"
    return False, locals().get("last", "no OK")


def received(relay, sub, event):
    for m in relay.messages():
        if m[0] == "EVENT" and m[1] == sub and m[2]["id"] == event["id"]:
            return m[2]["content"] == event["content"]
        if m[0] == "CLOSED" and m[1] == sub:
            return False
    return False


def check(host, size, timeout):
    result = {"relay": host, "ephemeral": False, "stored": False, "why": ""}
    why = []
    try:
        for kind, name, n in ((20445, "ephemeral", 300), (4455, "stored", size)):
            secret, to, now = secrets.token_bytes(32), public_key(secrets.token_bytes(32)), int(time.time())
            event = make_event(secret, os.urandom(32), kind, now, to, now + 7 * 86400 if kind == 4455 else 0,
                               os.urandom(n))
            query = {"kinds": [kind], "#p": [to.hex()], "since": now - 90}
            listener = Relay(host, timeout) if kind == 20445 else None
            if listener:
                listener.send(["REQ", "live", query])
                for m in listener.messages():
                    if m[0] in ("EOSE", "CLOSED"):
                        break
            ok, reason = publish(Relay(host, timeout), event)
            if not ok:
                why.append(f"{kind}: refused {reason}"[:120])
                continue
            if not listener:
                listener = Relay(host, timeout)
                listener.send(["REQ", "live", query])
            result[name] = received(listener, "live", event)
            if not result[name]:
                why.append(f"{kind}: accepted, not given back")
    except (OSError, ValueError, KeyError, IndexError) as error:
        why.append(str(error)[:120])
    result["why"] = "; ".join(why)
    return result


def write_fixture(path):
    cases = [(VECTORS[0][0], VECTORS[0][2], 20445, 1798400000, 0, b"knock knock"),
             (VECTORS[1][0], VECTORS[1][2], 4455, 1798400100, 1799004900, bytes(range(256)) * 3),
             (VECTORS[1][0], VECTORS[0][2], 20445, 1798400200, 0, b'\x01\xff"\\\n')]
    events = []
    for secret, aux, kind, created, expiration, content in cases:
        to = public_key(bytes.fromhex(VECTORS[0][0]))
        event = make_event(bytes.fromhex(secret), bytes.fromhex(aux), kind, created, to, expiration, content)
        events.append({"secret": secret, "aux": aux, "to": to.hex(), "kind": kind, "created": created,
                       "expiration": expiration, "content": content.hex(), "message": compact(["EVENT", event])})
    with open(path, "w", encoding="utf-8") as out:
        json.dump({"events": events}, out, indent=1)
        out.write("\n")


def main():
    args = argparse.ArgumentParser()
    args.add_argument("--relays", default=RELAYS)
    args.add_argument("--size", type=int, default=45 * 1024)
    args.add_argument("--timeout", type=float, default=12)
    args.add_argument("--write-fixture")
    opts = args.parse_args()
    try:
        check_vectors()
        if opts.write_fixture:
            write_fixture(opts.write_fixture)
            print(json.dumps({"ok": True, "written": opts.write_fixture}))
            return 0
        results = [check(host, opts.size, opts.timeout) for host in opts.relays.split(",") if host]
    except (OSError, ValueError) as error:
        print(json.dumps({"error": str(error)}))
        return 1
    both = sum(r["ephemeral"] and r["stored"] for r in results)
    out = {"ok": both >= 3, "both": both, "size": opts.size, "relays": results}
    if not out["ok"]:
        out["error"] = "fewer than three relays take both kinds"
    print(json.dumps(out))
    return 0 if out["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
