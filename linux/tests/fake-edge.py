#!/usr/bin/env python3
"""Minimal MODE=edge protocol fake for test_edge (contract R18)."""
import json
import os
import select
import sys
import time


def emit(obj):
    sys.stdout.write(json.dumps(obj, separators=(",", ":")) + "\n")
    sys.stdout.flush()


def main():
    if os.environ.get("MODE") != "edge":
        emit({"t": "failed", "why": "mode"})
        return 2
    first = sys.stdin.readline(4096)
    try:
        start = json.loads(first)
    except Exception:
        emit({"t": "failed", "why": "start"})
        return 2
    if not isinstance(start, dict) or start.get("t") != "start" or not start.get("secret"):
        emit({"t": "failed", "why": "start"})
        return 2
    port = int(start.get("port", 3478))
    pmin = int(start.get("min", 49160))
    pmax = int(start.get("max", pmin + 1))
    emit({"t": "ready", "port": port})
    emit({"t": "stats", "allocations": 0, "in": 0, "out": 0, "flows": []})
    next_stats = time.monotonic() + 1.0
    while True:
        wait = max(0.0, next_stats - time.monotonic())
        r, _, _ = select.select([sys.stdin], [], [], wait)
        if r:
            line = sys.stdin.readline(4096)
            if not line:
                return 0
            try:
                msg = json.loads(line)
            except Exception:
                continue
            kind = msg.get("t")
            if kind == "expect":
                emit({"t": "seen", "txn": msg.get("txn", "")})
            elif kind == "open":
                p1 = pmin
                p2 = min(pmin + 1, pmax)
                emit({"t": "opened", "ports": [p1, p2]})
        now = time.monotonic()
        if now >= next_stats:
            emit({"t": "stats", "allocations": 0, "in": 0, "out": 0, "flows": []})
            next_stats = now + 1.0


if __name__ == "__main__":
    sys.exit(main())
