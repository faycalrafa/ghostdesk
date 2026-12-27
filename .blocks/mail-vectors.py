#!/usr/bin/env python3
"""
name: mail-vectors
summary: Check the sealed-job test vectors (contract R7) with Python's `cryptography`, without the C or Kotlin code; with --write make them anew from fixed test keys.
params: --fixture PATH (default tests/fixtures/mail.json), --write (replace the fixture, then check it)
effects: read; with --write also writes the fixture
example: python3 .blocks/mail-vectors.py
"""
import argparse, base64, hashlib, json, struct, sys
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.hazmat.primitives.kdf.hkdf import HKDF

ROOT = Path(__file__).resolve().parent.parent
# Test values only, never keys of a person.
WRITER, RECEIVER, EARLIER, EPHEMERAL = (bytes([n]) * 32 for n in (11, 12, 13, 14))
NONCE = bytes(range(12))
WRITER_DEVICE, RECEIVER_DEVICE = "0123456789abcdeffedcba9876543210", "7a150ce4b296d83f00112233445566ff"
AT = 1798243200
MEDIA = b"a small file \x00\x01\x02" * 8
MSG = {"t": "msg", "id": "00112233445566778899aabbccddeeff", "text": "through a node, é",
       "at": AT * 1000, "kind": "text"}
FILE_MSG = {"t": "msg", "id": "ffeeddccbbaa99887766554433221100", "text": "", "at": AT * 1000 + 1, "kind": "file",
            "file": {"name": "note.bin", "mime": "application/octet-stream", "size": len(MEDIA),
                     "sha": hashlib.sha256(MEDIA).hexdigest()}}


def private(secret): return ec.derive_private_key(int.from_bytes(secret, "big"), ec.SECP256R1())


def point(key):
    return key.public_key().public_bytes(serialization.Encoding.X962, serialization.PublicFormat.UncompressedPoint)


def person_id(key_hex): return hashlib.sha256(bytes.fromhex(key_hex)).hexdigest()[:32]
def card_text(c): return f"lightsout-card-v1\n{c['key']}\n{c['name']}\n{c['at']}\n{','.join(c['devices'])}".encode()
def sign(secret, data): return private(secret).sign(data, ec.ECDSA(hashes.SHA256())).hex()


def verify(key_hex, sig_hex, data):
    public = ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), bytes.fromhex(key_hex))
    public.verify(bytes.fromhex(sig_hex), data, ec.ECDSA(hashes.SHA256()))


def card(secret, name, device):
    c = {"key": point(private(secret)).hex(), "name": name, "at": AT, "devices": [device], "was": []}
    return {**c, "sig": sign(secret, card_text(c))}


def job_id(writer, receiver, msg):
    return hashlib.sha256(f"lightsout-job-v1\n{writer}\n{receiver}\n{msg}".encode()).hexdigest()


def key_of(shared, ephemeral_point):
    return HKDF(hashes.SHA256(), 32, ephemeral_point, b"lightsout-mail-v1").derive(shared)


def public_of(point_bytes): return ec.EllipticCurvePublicKey.from_encoded_point(ec.SECP256R1(), point_bytes)


def seal(plain, receiver_key_hex, job):
    eph = private(EPHEMERAL)
    key = key_of(eph.exchange(ec.ECDH(), public_of(bytes.fromhex(receiver_key_hex))), point(eph))
    return b"\x01" + point(eph) + NONCE + AESGCM(key).encrypt(NONCE, plain, job.encode())


def make():
    writer, receiver, earlier = card(WRITER, "Writer", WRITER_DEVICE), card(RECEIVER, "Receiver", RECEIVER_DEVICE), \
        card(EARLIER, "Receiver", RECEIVER_DEVICE)
    jobs = []
    for name, msg, media, to in (("present", MSG, b"", receiver), ("file", FILE_MSG, MEDIA, receiver),
                                 ("earlier", MSG, b"", earlier)):
        job = job_id(person_id(writer["key"]), person_id(to["key"]), msg["id"])
        head = json.dumps({"v": 1, "person": writer, "msg": msg, "sig": sign(WRITER, f"lightsout-mail-v1\n{job}".encode())},
                          ensure_ascii=False, separators=(",", ":")).encode()
        plain = struct.pack(">I", len(head)) + head + media
        jobs.append({"name": name, "id": msg["id"], "text": msg["text"], "job": job,
                     "media": base64.b64encode(media).decode(), "sealed": base64.b64encode(seal(plain, to["key"], job)).decode()})
    return {"writer": {"secret": WRITER.hex(), "card": writer},
            "receiver": {"secret": RECEIVER.hex(), "card": receiver, "earlierSecret": EARLIER.hex(), "earlierKey": earlier["key"]},
            "jobs": jobs}


def check(fixture):
    writer, receiver = fixture["writer"], fixture["receiver"]
    wrong = []
    for c, secret in ((writer["card"], writer["secret"]), (receiver["card"], receiver["secret"])):
        if c["key"] != point(private(bytes.fromhex(secret))).hex(): wrong.append("card key")
        verify(c["key"], c["sig"], card_text(c))
    for j in fixture["jobs"]:
        secret = bytes.fromhex(receiver["earlierSecret" if j["name"] == "earlier" else "secret"])
        sealed = base64.b64decode(j["sealed"])
        eph, nonce = sealed[1:66], sealed[66:78]
        key = key_of(private(secret).exchange(ec.ECDH(), public_of(eph)), eph)
        plain = AESGCM(key).decrypt(nonce, sealed[78:], j["job"].encode())
        length = struct.unpack(">I", plain[:4])[0]
        head, media = json.loads(plain[4:4 + length]), plain[4 + length:]
        to = person_id(point(private(secret)).hex())
        if sealed[0] != 1: wrong.append("version")
        if j["job"] != job_id(person_id(head["person"]["key"]), to, head["msg"]["id"]): wrong.append("job id")
        if head["person"] != writer["card"] or head["msg"]["id"] != j["id"] or head["msg"]["text"] != j["text"]: wrong.append("content")
        if media != base64.b64decode(j["media"]): wrong.append("media")
        verify(head["person"]["key"], head["sig"], f"lightsout-mail-v1\n{j['job']}".encode())
        if eph != point(private(EPHEMERAL)) or sealed != seal(plain, point(private(secret)).hex(), j["job"]): wrong.append("sealed bytes")
    return wrong


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--fixture", default=str(ROOT / "tests/fixtures/mail.json")); p.add_argument("--write", action="store_true")
    args = p.parse_args()
    try:
        if args.write:
            Path(args.fixture).write_text(json.dumps(make(), indent=1, ensure_ascii=False) + "\n")
        fixture = json.loads(Path(args.fixture).read_text())
        wrong = check(fixture)
    except Exception as error:
        print(json.dumps({"error": f"{type(error).__name__}: {error}"[:200]})); return 1
    if wrong:
        print(json.dumps({"error": sorted(set(wrong))})); return 1
    print(json.dumps({"ok": True, "jobs": len(fixture["jobs"])})); return 0


if __name__ == "__main__":
    sys.exit(main())
