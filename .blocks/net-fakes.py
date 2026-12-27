#!/usr/bin/env python3
"""
name: net-fakes
summary: A small DHT of 20 nodes, two STUN ports and two Nostr relays on one address, for tests without the Internet. Prints their ports and serves until stdin closes.
params: --host IP (default 127.0.0.1), --loss PERCENT (of UDP answers), --symmetric (STUN and DHT report another port to each asker, as such a NAT would), --nodes N, --cert PEM --key PEM (relays over TLS), --self-test
effects: listens on the given address only
example: python3 .blocks/net-fakes.py --loss 5 --symmetric
"""
import argparse, asyncio, base64, hashlib, importlib.util, json, os, random, ssl, struct, sys
from pathlib import Path

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives.asymmetric import ed25519

_spec = importlib.util.spec_from_file_location("relay_check", Path(__file__).with_name("relay-check.py"))
nostr = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(nostr)
COOKIE = bytes.fromhex("2112a442")


def bencode(v):
    if isinstance(v, int):
        return b"i%de" % v
    if isinstance(v, bytes):
        return b"%d:%s" % (len(v), v)
    if isinstance(v, list):
        return b"l" + b"".join(map(bencode, v)) + b"e"
    return b"d" + b"".join(bencode(k) + bencode(v[k]) for k in sorted(v)) + b"e"


def bdecode(data, at=0, depth=0):
    head = data[at:at + 1]
    if depth > 8:
        raise ValueError("too deep")
    if head == b"i":
        end = data.index(b"e", at)
        return int(data[at + 1:end]), end + 1
    if head in (b"l", b"d"):
        at, items = at + 1, []
        while data[at:at + 1] != b"e":
            item, at = bdecode(data, at, depth + 1)
            items.append(item)
        return (items if head == b"l" else dict(zip(items[::2], items[1::2]))), at + 1
    colon = data.index(b":", at)
    end = colon + 1 + int(data[at:colon])
    if end > len(data):
        raise ValueError("cut")
    return data[colon + 1:end], end


def compact_addr(ip, port):
    return bytes(map(int, ip.split("."))) + struct.pack(">H", port)


class Udp(asyncio.DatagramProtocol):
    def __init__(self, net, index):
        self.net, self.index = net, index

    def connection_made(self, transport):
        self.transport = transport
        self.port = transport.get_extra_info("sockname")[1]

    def datagram_received(self, data, addr):
        try:
            answer = self.answer(data, addr)
        except (ValueError, KeyError, IndexError, TypeError):
            return
        if answer and random.uniform(0, 100) >= self.net.loss:
            self.transport.sendto(answer, addr)

    def seen_port(self, port):
        return 1024 + (port + 1 + self.index) % 60000 if self.net.symmetric else port


class Stun(Udp):
    def answer(self, data, addr):
        if len(data) < 20 or data[:2] != b"\x00\x01" or data[4:8] != COOKIE:
            return None
        where = compact_addr(addr[0], self.seen_port(addr[1]))
        ip = bytes(a ^ b for a, b in zip(where[:4], COOKIE))
        port = bytes(a ^ b for a, b in zip(where[4:], COOKIE[:2]))
        return b"\x01\x01\x00\x0c" + data[4:20] + b"\x00\x20\x00\x08\x00\x01" + port + ip


class Node(Udp):
    def __init__(self, net, index):
        super().__init__(net, index)
        self.id, self.items = os.urandom(20), {}

    def nearest(self, target):
        near = sorted(self.net.nodes, key=lambda n: bytes(a ^ b for a, b in zip(n.id, target)))[:8]
        return b"".join(n.id + compact_addr(self.net.host, n.port) for n in near)

    def answer(self, data, addr):
        message, _ = bdecode(data)
        if message.get(b"y") != b"q":
            return None
        q, a = message[b"q"], message[b"a"]
        r = {b"id": self.id}
        token = hashlib.sha1(self.id + addr[0].encode()).digest()[:8]
        if q == b"find_node":
            r[b"nodes"] = self.nearest(a[b"target"])
        elif q == b"get":
            r.update({b"nodes": self.nearest(a[b"target"]), b"token": token})
            r.update(self.items.get(a[b"target"], {}))
        elif q == b"put":
            salt, seq, value = a.get(b"salt", b""), a[b"seq"], a[b"v"]
            signed = (b"4:salt" + bencode(salt) if salt else b"") + b"3:seqi%de1:v" % seq + bencode(value)
            target = hashlib.sha1(a[b"k"] + salt).digest()
            try:
                ed25519.Ed25519PublicKey.from_public_bytes(a[b"k"]).verify(a[b"sig"], signed)
            except InvalidSignature:
                return None
            if a[b"token"] != token or len(bencode(value)) > 1000 or seq < self.items.get(target, {}).get(b"seq", 0):
                return None
            self.items[target] = {b"k": a[b"k"], b"sig": a[b"sig"], b"seq": seq, b"v": value}
        elif q != b"ping":
            return None
        return bencode({b"t": message[b"t"], b"y": b"r", b"r": r,
                        b"ip": compact_addr(addr[0], self.seen_port(addr[1]))})


class Relay:
    def __init__(self):
        self.stored, self.live = [], {}  # live: writer -> {subscription: filters}

    def fits(self, event, filters):
        return any(event["kind"] in f.get("kinds", [event["kind"]]) and event["created_at"] >= f.get("since", 0)
                   and (not f.get("#p") or any(t[0] == "p" and t[1] in f["#p"] for t in event["tags"]))
                   for f in filters)

    def send(self, writer, value):
        writer.write(nostr.frame(nostr.compact(value).encode(), masked=False))

    def take(self, writer, message):
        if message[0] == "EVENT":
            event = message[1]
            good = nostr.event_id(event).hex() == event["id"] and nostr.verify(
                bytes.fromhex(event["pubkey"]), bytes.fromhex(event["id"]), bytes.fromhex(event["sig"]))
            self.send(writer, ["OK", event["id"], good, "" if good else "invalid: signature"])
            if good:
                if not 20000 <= event["kind"] < 30000:
                    self.stored.append(event)
                for other, subs in self.live.items():
                    for sub, filters in subs.items():
                        if self.fits(event, filters):
                            self.send(other, ["EVENT", sub, event])
        elif message[0] == "REQ":
            self.live[writer][message[1]] = message[2:]
            for event in self.stored:
                if self.fits(event, message[2:]):
                    self.send(writer, ["EVENT", message[1], event])
            self.send(writer, ["EOSE", message[1]])
        elif message[0] == "CLOSE":
            self.live[writer].pop(message[1], None)

    async def serve(self, reader, writer):
        try:
            head = (await reader.readuntil(b"\r\n\r\n")).decode()
            fields = dict(line.split(": ", 1) for line in head.split("\r\n")[1:] if ": " in line)
            key = next(v for k, v in fields.items() if k.lower() == "sec-websocket-key")
            accept = base64.b64encode(hashlib.sha1((key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11").encode()).digest())
            writer.write(b"HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                         b"Sec-WebSocket-Accept: " + accept + b"\r\n\r\n")
            self.live[writer] = {}
            buffer, parts = bytearray(), b""
            while chunk := await reader.read(65536):
                buffer += chunk
                while got := nostr.take_frame(buffer):
                    final, opcode, payload = got
                    if opcode == 8:
                        return
                    if opcode == 9:
                        writer.write(nostr.frame(payload, 10, masked=False))
                    elif opcode in (0, 1):
                        parts += payload
                        if len(parts) > 128 * 1024:
                            return
                        if final:
                            message, parts = json.loads(parts), b""
                            self.take(writer, message)
                await writer.drain()
        except (OSError, ValueError, KeyError, IndexError, StopIteration, asyncio.IncompleteReadError):
            pass
        finally:
            self.live.pop(writer, None)
            writer.close()


class Net:
    def __init__(self, opts):
        self.host, self.loss, self.symmetric, self.nodes = opts.host, opts.loss, opts.symmetric, []
        self.tls = None
        if opts.cert:
            self.tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            self.tls.load_cert_chain(opts.cert, opts.key)

    async def start(self, count):
        loop = asyncio.get_running_loop()
        for i in range(count):
            _, node = await loop.create_datagram_endpoint(lambda: Node(self, i), local_addr=(self.host, 0))
            self.nodes.append(node)
        stun = [(await loop.create_datagram_endpoint(lambda: Stun(self, i), local_addr=(self.host, 0)))[1]
                for i in range(2)]
        relays = [await asyncio.start_server(Relay().serve, self.host, 0, ssl=self.tls) for _ in range(2)]
        scheme = "wss" if self.tls else "ws"
        return {"dht": [f"{self.host}:{n.port}" for n in self.nodes[:3]],
                "stun": [f"{self.host}:{s.port}" for s in stun],
                "relays": [f"{scheme}://{self.host}:{r.sockets[0].getsockname()[1]}" for r in relays]}


class Ask(asyncio.DatagramProtocol):
    def __init__(self):
        self.got = asyncio.get_running_loop().create_future()

    def datagram_received(self, data, addr):
        if not self.got.done():
            self.got.set_result(data)


async def udp_ask(where, data):
    host, port = where.split(":")
    transport, ask = await asyncio.get_running_loop().create_datagram_endpoint(Ask, remote_addr=(host, int(port)))
    transport.sendto(data)
    try:
        return await asyncio.wait_for(ask.got, 3)
    finally:
        transport.close()


async def self_test(ports):
    """One ping, one binding request and one event through both kinds of relay storage."""
    pong = await udp_ask(ports["dht"][0], bencode({b"t": b"abcd", b"y": b"q", b"q": b"ping", b"a": {b"id": b"x" * 20}}))
    bound = await udp_ask(ports["stun"][0], b"\x00\x01\x00\x00" + COOKIE + os.urandom(12))
    host, port = ports["relays"][0].split("//")[1].split(":")
    reader, writer = await asyncio.open_connection(host, int(port))
    writer.write(b"GET / HTTP/1.1\r\nHost: x\r\nSec-WebSocket-Key: AAAAAAAAAAAAAAAAAAAAAA==\r\n\r\n")
    await reader.readuntil(b"\r\n\r\n")
    to = nostr.public_key(os.urandom(31) + b"\x01")
    event = nostr.make_event(os.urandom(31) + b"\x01", os.urandom(32), 4455, 100, to, 0, b"hello")
    for message in (["EVENT", event], ["REQ", "s", {"kinds": [4455], "#p": [to.hex()]}]):
        writer.write(nostr.frame(nostr.compact(message).encode()))
    buffer, seen = bytearray(), []
    while "EOSE" not in seen:
        buffer += await asyncio.wait_for(reader.read(65536), 5)
        while got := nostr.take_frame(buffer):
            seen.append(json.loads(got[2])[0])
    writer.close()
    return bdecode(pong)[0][b"y"] == b"r" and bound[:2] == b"\x01\x01" and seen == ["OK", "EVENT", "EOSE"]


async def run(opts):
    ports = await Net(opts).start(opts.nodes)
    if opts.self_test:
        ok = await self_test(ports)
        print(json.dumps({"ok": ok} if ok else {"error": "a fake did not answer as expected"}))
        return 0 if ok else 1
    print(json.dumps(ports), flush=True)
    await asyncio.get_running_loop().run_in_executor(None, sys.stdin.buffer.read)
    return 0


def main():
    args = argparse.ArgumentParser()
    args.add_argument("--host", default="127.0.0.1")
    args.add_argument("--loss", type=float, default=0)
    args.add_argument("--symmetric", action="store_true")
    args.add_argument("--nodes", type=int, default=20)
    args.add_argument("--cert")
    args.add_argument("--key")
    args.add_argument("--self-test", action="store_true")
    try:
        return asyncio.run(run(args.parse_args()))
    except KeyboardInterrupt:
        return 0
    except (OSError, ValueError) as error:
        print(json.dumps({"error": str(error)}))
        return 1


if __name__ == "__main__":
    sys.exit(main())
