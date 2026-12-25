#!/usr/bin/env python3
"""
name: pairing-vectors
summary: Compute the nearby pairing test vectors (passkey and account secret) from the contract with the standard library alone, check the RFC 5054 group from its formula and by primality, and compare them with the fixture.
params: --fixture PATH (default tests/fixtures/nearby-pairing.json), --write (replace the fixture instead of comparing)
effects: read; with --write also writes the fixture
example: python3 .blocks/pairing-vectors.py
"""
import argparse, hashlib, hmac, json, sys, unicodedata
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LEN, ROUNDS, G = 384, 600000, 5
ID_A, ID_B = "0123456789abcdeffedcba9876543210", "7a150ce4b296d83f00112233445566ff"
# (passkey as typed, attempt): attempts 2 and 3 were searched for a leading zero byte in A and in S,
# since forgetting to pad is the usual mistake.
PASSKEYS = [("ghost1", 1), ("Ze\u0301bre \u20ac \U0001F47B", 445), ("0123456789abcdef" * 4, 331)]


def sha(*parts): return hashlib.sha256(b"".join(parts)).digest()
def seed(label, n): return sha(b"ghostdesk-test", label, str(n).encode())
def pad(n): return n.to_bytes(LEN, "big")
def num(b): return int.from_bytes(b, "big")


def pi_bits(bits):
    """floor(2^bits * pi), by Machin's formula in whole numbers."""
    one = 1 << (bits + 64)
    def arctan_inverse(x):
        term = total = one // x
        n, sign = 3, -1
        while term:
            term //= x * x
            total += sign * (term // n)
            n, sign = n + 2, -sign
        return total
    return 4 * (4 * arctan_inverse(5) - arctan_inverse(239)) >> 64


def is_prime(n):
    """Miller-Rabin with the first 40 primes as bases."""
    bases = [p for p in range(2, 174) if all(p % q for q in range(2, p))]
    if any(n % p == 0 for p in bases): return n in bases
    d, r = n - 1, 0
    while d % 2 == 0: d, r = d // 2, r + 1
    for a in bases:
        x = pow(a, d, n)
        if x in (1, n - 1): continue
        for _ in range(r - 1):
            x = x * x % n
            if x == n - 1: break
        else: return False
    return True


def group():
    """RFC 5054 appendix A, 3072 bits: the prime of RFC 3526 section 4, with a generator of the whole group."""
    n = 2**3072 - 2**3008 - 1 + 2**64 * (pi_bits(2942) + 1690314)
    if not (n.bit_length() == 3072 and is_prime(n) and is_prime((n - 1) // 2)):
        raise ValueError("the group is not a safe prime")
    # N = 2q + 1 with q prime: a number that is not a square has order 2q, all of the group.
    if pow(G, (n - 1) // 2, n) != n - 1: raise ValueError("5 does not generate the group")
    return n


def pbkdf2(password, salt):
    """One 32-byte block, written out; the library's own function must agree."""
    mac = hmac.new(password, None, hashlib.sha256)
    def prf(data):
        m = mac.copy()
        m.update(data)
        return m.digest()
    u = prf(salt + b"\0\0\0\1")
    total = num(u)
    for _ in range(ROUNDS - 1):
        u = prf(u)
        total ^= num(u)
    out = total.to_bytes(32, "big")
    if out != hashlib.pbkdf2_hmac("sha256", password, salt, ROUNDS, 32): raise ValueError("PBKDF2 differs")
    return out


def exchange(N, k, passkey, salt, x, attempt):
    ids, v = (ID_A + ID_B).encode(), pow(G, x, N)
    a, b = seed(b"secret-a", attempt), seed(b"secret-b", attempt)
    A, B = pow(G, num(a), N), (k * v + pow(G, num(b), N)) % N
    u = num(sha(pad(A), pad(B)))
    S = pow(A * pow(v, u, N) % N, num(b), N)
    if S != pow((B - k * v) % N, num(a) + u * x, N): raise ValueError("the two sides differ")
    K = sha(pad(S))
    m1 = sha(b"ghostdesk-m1", ids, salt, pad(A), pad(B), K)
    return {"passkey": passkey, "salt": salt.hex(), "x": x.to_bytes(32, "big").hex(), "verifier": pad(v).hex(),
            "secretA": a.hex(), "a": pad(A).hex(), "secretB": b.hex(), "b": pad(B).hex(),
            "u": u.to_bytes(32, "big").hex(), "s": pad(S).hex(), "k": K.hex(), "m1": m1.hex(),
            "m2": sha(b"ghostdesk-m2", ids, m1, K).hex()}


# (username, passkey): the case of ASCII letters in a username does not count, all else does.
ACCOUNTS = [("Karim", "correct horse"), ("karim", "correct horse"), ("\u00c9lodie R", "Z\u00e9bre \u20ac \U0001F47B 9")]


def account(user, passkey):
    folded = "".join(c.lower() if "A" <= c <= "Z" else c for c in user.strip(" "))
    secret = hashlib.pbkdf2_hmac("sha256", unicodedata.normalize("NFC", passkey).encode(),
                                 b"ghostdesk-account|" + folded.encode(), ROUNDS, 32)
    return {"user": user, "passkey": passkey, "secret": secret.hex()}


def vectors():
    N = group()
    k = num(sha(pad(N), pad(G)))
    out = {"idA": ID_A, "idB": ID_B, "group": {"n": pad(N).hex(), "g": G, "k": k.to_bytes(32, "big").hex()}, "passkeys": []}
    for i, (typed, attempt) in enumerate(PASSKEYS):
        passkey, salt = unicodedata.normalize("NFC", typed), seed(b"salt", i)[:16]
        x = num(pbkdf2(passkey.encode(), salt))
        out["passkeys"].append({"typed": typed, **exchange(N, k, passkey, salt, x, attempt)})
    if not (out["passkeys"][1]["a"].startswith("00") and out["passkeys"][2]["s"].startswith("00")):
        raise ValueError("the attempts no longer cover a leading zero")
    out["accounts"] = [account(*a) for a in ACCOUNTS]
    return out


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--fixture", default=str(ROOT / "tests/fixtures/nearby-pairing.json"))
    p.add_argument("--write", action="store_true")
    args = p.parse_args()
    want, path = vectors(), Path(args.fixture)
    if args.write: path.write_text(json.dumps(want, indent=2) + "\n", encoding="utf-8")
    elif json.loads(path.read_text(encoding="utf-8")) != want: raise ValueError(f"{path} differs")
    print(json.dumps({"ok": True, "group": "RFC 5054 3072-bit", "passkeys": len(want["passkeys"]),
                      "accounts": len(want["accounts"]), "written": args.write}))


if __name__ == "__main__":
    try: main()
    except Exception as e:
        print(json.dumps({"error": str(e)}))
        sys.exit(1)
