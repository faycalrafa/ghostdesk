#!/usr/bin/env python3
"""
name: person-vectors
summary: Verify the person card test vectors (C12) with the openssl command line; with --write sign them anew from three fixed test secrets.
params: --fixture PATH (default tests/fixtures/person-cards.json), --write (replace the fixture, then verify it)
effects: read; temporary key files, removed again; with --write also writes the fixture
example: python3 .blocks/person-vectors.py
"""
import argparse, hashlib, json, re, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
# Test values only, never keys of a person.
SECRETS = [bytes([1]) * 32, bytes([2]) * 32, bytes([3]) * 32]
PHONE, DESK = "0123456789abcdeffedcba9876543210", "7a150ce4b296d83f00112233445566ff"
AT = 1798243200
SPKI = bytes.fromhex("3059301306072a8648ce3d020106082a8648ce3d030107034200")
WHYS = ["changed name", "peer not in devices", "unsorted devices", "65 devices", "wrong was signature",
        "was leads nowhere", "key not on the curve", "name with a line break", "upper-case hex"]


def openssl(*args, data=None, check=True):
    done = subprocess.run(["openssl", *map(str, args)], input=data, capture_output=True)
    if check and done.returncode: raise ValueError("openssl failed: " + done.stderr.decode(errors="replace")[:200])
    return done


def person_id(key): return hashlib.sha256(bytes.fromhex(key)).hexdigest()[:32]
def card_text(c): return f"lightsout-card-v1\n{c['key']}\n{c['name']}\n{c['at']}\n{','.join(c['devices'])}".encode()
def move_text(old, new): return f"lightsout-move-v1\n{old}\n{new}".encode()


class Key:
    """A P-256 key pair from its secret: SEC1 DER without the public point, which openssl computes."""
    def __init__(self, tmp, secret):
        der = bytes.fromhex("30310201010420") + secret + bytes.fromhex("a00a06082a8648ce3d030107")
        self.path = tmp / f"{secret[0]}.der"
        self.path.write_bytes(der)
        self.public = openssl("ec", "-inform", "DER", "-in", self.path, "-pubout", "-outform", "DER").stdout[-65:].hex()

    def sign(self, data):
        return openssl("dgst", "-sha256", "-keyform", "DER", "-sign", self.path, data=data).stdout.hex()


def verifies(tmp, key, sig, data):
    """A key that is not on the curve does not load, so nothing verifies with it."""
    pub, mark = tmp / "pub.der", tmp / "sig.bin"
    pub.write_bytes(SPKI + bytes.fromhex(key))
    mark.write_bytes(bytes.fromhex(sig))
    return openssl("dgst", "-sha256", "-keyform", "DER", "-verify", pub, "-signature", mark,
                   data=data, check=False).returncode == 0


def matches(pattern, value): return isinstance(value, str) and re.fullmatch(pattern, value) is not None


def valid_from(tmp, card, peer):
    key, sig = r"04[0-9a-f]{128}", r"(?:[0-9a-f]{2}){8,72}"
    if set(card) != {"key", "name", "at", "devices", "was", "sig"}: return False
    name, devices, was = card["name"], card["devices"], card["was"]
    if not (matches(key, card["key"]) and matches(sig, card["sig"]) and type(card["at"]) is int and card["at"] >= 0):
        return False
    if not (isinstance(name, str) and 1 <= len(name.encode()) <= 63 and name.isprintable()): return False
    if not (1 <= len(devices) <= 64 and all(matches(r"[0-9a-f]{32}", d) for d in devices)): return False
    if devices != sorted(set(devices)) or peer not in devices or len(was) > 4: return False
    if not all(set(w) == {"key", "to", "sig"} and matches(key, w["key"]) and matches(sig, w["sig"]) for w in was):
        return False
    later = [w["key"] for w in was] + [card["key"]]
    if len(set(later)) != len(later) or not all(w["to"] in later[i + 1:] for i, w in enumerate(was)): return False
    return (verifies(tmp, card["key"], card["sig"], card_text(card))
            and all(verifies(tmp, w["key"], w["sig"], move_text(w["key"], w["to"])) for w in was))


def vectors(tmp):
    one, two, three = (Key(tmp, s) for s in SECRETS)

    def card(signer, name="Karim", at=AT, devices=(PHONE, DESK), was=(), key=None):
        c = {"key": key or signer.public, "name": name, "at": at, "devices": list(devices), "was": list(was)}
        c["sig"] = signer.sign(card_text(c))
        return c

    def move(old, new, signer=None):
        return {"key": old.public, "to": new.public, "sig": (signer or old).sign(move_text(old.public, new.public))}

    def bad(why, c, peer=PHONE): return {"card": c, "peer": peer, "why": why}

    plain = card(one)
    moved = card(two, at=AT + 1, was=[move(one, two)])
    twice = card(three, at=AT + 2, was=[move(one, two), move(two, three)])
    many = sorted([PHONE] + [f"{n:032x}" for n in range(1, 65)])
    off_curve = one.public[:-2] + f"{int(one.public[-2:], 16) ^ 1:02x}"
    upper = dict(plain, sig=plain["sig"].upper())
    return {
        "valid": [{"card": c, "peer": p, "person": person_id(c["key"])} for c, p in (
            (plain, PHONE), (card(one, name="\u00c9lodie R \U0001F47B", devices=[DESK]), DESK), (moved, DESK), (twice, PHONE))],
        "moved": [{"card": moved, "old": person_id(one.public), "new": person_id(two.public)},
                  {"card": twice, "old": person_id(one.public), "new": person_id(three.public)}],
        "invalid": [
            bad("changed name", dict(plain, name="Karin")),
            bad("peer not in devices", card(one, devices=[DESK])),
            bad("unsorted devices", card(one, devices=[DESK, PHONE])),
            bad("65 devices", card(one, devices=many)),
            bad("wrong was signature", card(two, at=AT + 1, was=[move(one, two, signer=two)])),
            bad("was leads nowhere", card(three, at=AT + 2, was=[move(one, two)])),
            bad("key not on the curve", card(one, key=off_curve)),
            bad("name with a line break", card(one, name="Kar\nim")),
            bad("upper-case hex", upper),
        ],
    }


def check(tmp, v):
    for i, entry in enumerate(v["valid"]):
        if not valid_from(tmp, entry["card"], entry["peer"]) or person_id(entry["card"]["key"]) != entry["person"]:
            raise ValueError(f"valid card {i} is refused")
    if not v["moved"]: raise ValueError("no moved card")
    for entry in v["moved"]:
        c = entry["card"]
        if not (valid_from(tmp, c, c["devices"][0]) and person_id(c["key"]) == entry["new"]
                and entry["old"] in [person_id(w["key"]) for w in c["was"]]):
            raise ValueError("a moved card does not prove its earlier key")
    if [e["why"] for e in v["invalid"]] != WHYS: raise ValueError("the invalid cases differ from the list")
    for entry in v["invalid"]:
        if valid_from(tmp, entry["card"], entry["peer"]): raise ValueError(f"accepted: {entry['why']}")


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--fixture", default=str(ROOT / "tests/fixtures/person-cards.json"))
    p.add_argument("--write", action="store_true")
    args = p.parse_args()
    path = Path(args.fixture)
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder)
        if args.write: path.write_text(json.dumps(vectors(tmp), indent=2) + "\n", encoding="utf-8")
        v = json.loads(path.read_text(encoding="utf-8"))
        check(tmp, v)
    print(json.dumps({"ok": True, "valid": len(v["valid"]), "invalid": len(v["invalid"])}))


if __name__ == "__main__":
    try: main()
    except Exception as e:
        print(json.dumps({"error": str(e)}))
        sys.exit(1)
