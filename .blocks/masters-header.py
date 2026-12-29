#!/usr/bin/env python3
"""
name: masters-header
summary: Validate relay/masters.json by R16 and write GD_MASTERS_BUILTIN in linux/src/net/gd_masters_list.h, or check that it is up to date.
params: --json FILE (default relay/masters.json), --out FILE (default linux/src/net/gd_masters_list.h), --check (exit 1 if --out differs)
effects: writes --out with #pragma once, a generated comment, and GD_MASTERS_BUILTIN; reads only with --check
example: python3 .blocks/masters-header.py --json relay/masters.json --out linux/src/net/gd_masters_list.h --check
"""
import argparse
import datetime
import json
import math
import re
import sys
from pathlib import Path
from urllib.parse import urlsplit

MAX_BYTES = 8000
MAX_MASTERS = 32
ID_RE = re.compile(r"^[a-z0-9-]{1,32}$")
DATE_RE = re.compile(r"^\d{4}-\d{2}-\d{2}$")


def fail(message):
    print(json.dumps({"error": message}, separators=(",", ":")))
    sys.exit(1)


def is_num(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(value)


def check_url(value, scheme, need_path):
    if not isinstance(value, str) or any(ch.isspace() or ord(ch) < 0x20 for ch in value):
        return False
    parts = urlsplit(value)
    if parts.scheme != scheme or not parts.hostname:
        return False
    if parts.username is not None or parts.password is not None or "@" in parts.netloc:
        return False
    if parts.query or parts.fragment or "?" in value or "#" in value:
        return False
    try:
        port = parts.port
    except ValueError:
        return False
    if port is not None and not (1 <= port <= 65535):
        return False
    if need_path:
        return parts.path.startswith("/")
    return parts.path == ""


def validate(raw):
    if len(raw) > MAX_BYTES:
        fail(f"masters file exceeds {MAX_BYTES} bytes")
    try:
        data = json.loads(raw.decode("utf-8"))
    except (UnicodeDecodeError, json.JSONDecodeError) as exc:
        fail(f"invalid JSON: {exc}")
    if not isinstance(data, dict):
        fail("root must be a JSON object")
    if isinstance(data.get("version"), bool) or data.get("version") != 1:
        fail("version must be 1")
    updated = data.get("updated_at")
    if not isinstance(updated, str) or not DATE_RE.match(updated):
        fail("updated_at must be YYYY-MM-DD")
    try:
        datetime.date.fromisoformat(updated)
    except ValueError:
        fail("updated_at is not a valid date")
    masters = data.get("masters")
    if not isinstance(masters, list):
        fail("masters must be an array")
    if len(masters) > MAX_MASTERS:
        fail(f"masters has more than {MAX_MASTERS} entries")
    seen_ids = set()
    for i, entry in enumerate(masters):
        if not isinstance(entry, dict):
            fail(f"masters[{i}] must be an object")
        mid = entry.get("id")
        if not isinstance(mid, str) or not ID_RE.match(mid):
            fail(f"masters[{i}].id is invalid")
        if mid in seen_ids:
            fail(f"duplicate master id: {mid}")
        seen_ids.add(mid)
        region = entry.get("region")
        if not isinstance(region, str) or not ID_RE.match(region):
            fail(f"masters[{i}].region is invalid")
        if not check_url(entry.get("signal_url"), "wss", need_path=True):
            fail(f"masters[{i}].signal_url is invalid")
        if not check_url(entry.get("api_url"), "https", need_path=False):
            fail(f"masters[{i}].api_url is invalid")
        if "lat" in entry and (not is_num(entry["lat"]) or not (-90 <= entry["lat"] <= 90)):
            fail(f"masters[{i}].lat is invalid")
        if "lon" in entry and (not is_num(entry["lon"]) or not (-180 <= entry["lon"] <= 180)):
            fail(f"masters[{i}].lon is invalid")
    return data


def render(data):
    compact = json.dumps(data, separators=(",", ":"), ensure_ascii=True)
    literal = compact.replace("\\", "\\\\").replace('"', '\\"')
    return (
        "#pragma once\n"
        "/* Written by .blocks/masters-header.py from relay/masters.json. Do not edit. */\n"
        f'#define GD_MASTERS_BUILTIN "{literal}"\n'
    )


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--json", default="relay/masters.json")
    ap.add_argument("--out", default="linux/src/net/gd_masters_list.h")
    ap.add_argument("--check", action="store_true")
    a = ap.parse_args()

    json_path = Path(a.json)
    out_path = Path(a.out)
    try:
        raw = json_path.read_bytes()
    except OSError as exc:
        fail(f"cannot read {json_path}: {exc}")

    data = validate(raw)
    expected = render(data)
    current = out_path.read_text(encoding="utf-8") if out_path.exists() else None
    changed = current != expected

    if a.check:
        if changed:
            fail("gd_masters_list.h is not up to date")
        print(json.dumps({"masters": len(data["masters"]), "changed": False}))
        return

    if changed:
        out_path.parent.mkdir(parents=True, exist_ok=True)
        out_path.write_text(expected, encoding="utf-8")
    print(json.dumps({"masters": len(data["masters"]), "changed": changed}))


if __name__ == "__main__":
    main()
