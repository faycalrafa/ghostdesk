#!/usr/bin/env python3
"""
name: reach-vectors
summary: Compute the find-key vectors (R6) with hashlib and cryptography, without the C code, and compare them with the fixture.
params: --fixture PATH (default tests/fixtures/reach-find.json), --write (replace the fixture instead of comparing)
effects: read; with --write also writes the fixture
example: python3 .blocks/reach-vectors.py
"""
import argparse, hashlib, hmac, json, sys
from pathlib import Path

from cryptography.hazmat.primitives import serialization
from cryptography.hazmat.primitives.asymmetric import ec, ed25519

ROOT = Path(__file__).resolve().parent.parent
# secp256k1 group order
ORDER = 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFEBAAEDCE6AF48A03BBFD25E8CD0364141
CASES = [("faycal", "0123456789abcdef"), ("nouhcc", "fedcba9876543210"), ("\u00dcnal \u00e9", "00a1b2c3d4e5f607")]


def vector(user, code):
    f = hashlib.sha256(f"lightsout-find-v1\n{user}\n{code}".encode()).digest()
    label = lambda name: hmac.new(f, name.encode(), hashlib.sha256).digest()
    seed = label("sign")
    sign_public = ed25519.Ed25519PrivateKey.from_private_bytes(seed).public_key().public_bytes(
        serialization.Encoding.Raw, serialization.PublicFormat.Raw)
    secret, n = label("nostr"), 0
    while not 0 < int.from_bytes(secret, "big") < ORDER:
        n += 1
        secret = label(f"nostr{n}")
    point = ec.derive_private_key(int.from_bytes(secret, "big"), ec.SECP256K1()).public_key().public_numbers()
    return {"user": user, "code": code, "f": f.hex(), "sign_seed": seed.hex(), "sign_public": sign_public.hex(),
            "seal": label("seal").hex(), "nostr_secret": secret.hex(), "nostr_public": point.x.to_bytes(32, "big").hex()}


def main():
    args = argparse.ArgumentParser()
    args.add_argument("--fixture", default=str(ROOT / "tests/fixtures/reach-find.json"))
    args.add_argument("--write", action="store_true")
    opts = args.parse_args()
    path, made = Path(opts.fixture), {"vectors": [vector(*case) for case in CASES]}
    try:
        if opts.write:
            path.write_text(json.dumps(made, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        elif json.loads(path.read_text(encoding="utf-8")) != made:
            raise ValueError("the fixture does not match the computed vectors")
    except (OSError, ValueError) as error:
        print(json.dumps({"error": str(error)}))
        return 1
    print(json.dumps({"ok": True, "vectors": len(made["vectors"]), "written": opts.write}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
