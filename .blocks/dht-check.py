#!/usr/bin/env python3
"""
name: dht-check
summary: Put one random record on the real DHT under a throw-away key and read it back through a second socket, with the C code.
params: --bin PATH (default linux/build-full/test_reach_dht), --timeout SECONDS
effects: network (the real DHT and STUN servers, random content only)
example: python3 .blocks/dht-check.py
"""
import argparse, json, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main():
    args = argparse.ArgumentParser()
    args.add_argument("--bin", default=str(ROOT / "linux/build-full/test_reach_dht"))
    args.add_argument("--timeout", type=float, default=90)
    opts = args.parse_args()
    try:
        done = subprocess.run([opts.bin, "--live"], capture_output=True, text=True, timeout=opts.timeout)
        out = json.loads(done.stdout.strip().splitlines()[-1])
    except (OSError, subprocess.TimeoutExpired, ValueError, IndexError) as error:
        print(json.dumps({"error": str(error)[:200]}))
        return 1
    if done.returncode or not out.get("ok"):
        out["error"] = "the record was not read back"
    print(json.dumps(out))
    return 1 if "error" in out else 0


if __name__ == "__main__":
    sys.exit(main())
