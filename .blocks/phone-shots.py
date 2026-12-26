#!/usr/bin/env python3
# name: phone-shots
# summary: walk through the app on a connected, unlocked phone, save a picture of each step, report small and cut-off controls.
# params: --serial <id> --steps <file> --out <dir> [--package com.ghostdesk.android] [--adb adb]
# effects: brings the app to the front, taps, swipes and presses keys on that phone; never types, installs or stops the app.
# example: python3 .blocks/phone-shots.py --serial 0A1B2C3D --steps steps.json --out /tmp/shots
# steps: [{"name": "chats", "tap": "text or description" | "key": 4 | "swipe": [x1, y1, x2, y2, ms] | null}]
import argparse, json, re, subprocess, sys, time
import xml.etree.ElementTree as ET
from pathlib import Path

LIMIT = 15  # seconds for each adb call
SETTLE = 1.5
MIN_DP = 48
DUMP = "/data/local/tmp/ghostdesk-ui.xml"


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--serial", required=True)
    p.add_argument("--steps", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--package", default="com.ghostdesk.android")
    p.add_argument("--adb", default="adb")
    a = p.parse_args()
    steps = json.loads(Path(a.steps).read_text(encoding="utf-8"))
    if not isinstance(steps, list) or not all(re.fullmatch(r"[\w-]+", str(s.get("name", ""))) for s in steps):
        raise ValueError("steps must be a list of objects with a simple name")
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)

    def adb(*args):
        return subprocess.run([a.adb, "-s", a.serial, *args], timeout=LIMIT, capture_output=True, check=True).stdout

    def shell(*args):
        return adb("shell", *args).decode("utf-8", "replace")

    def check_unlocked():
        window = shell("dumpsys", "window")
        if re.search(r"(mShowingLockscreen|mDreamingLockscreen|isKeyguardShowing|mKeyguardShowing|\bshowing)=true", window):
            raise RuntimeError("locked")

    def nodes():
        """What is on the screen. While something moves the phone refuses to tell, so it is asked again."""
        for attempt in range(3):
            shell("rm", "-f", DUMP)
            try:
                shell("uiautomator", "dump", DUMP)
                root = ET.fromstring(adb("exec-out", "cat", DUMP).decode("utf-8", "replace"))
                break
            except (ET.ParseError, subprocess.SubprocessError):
                if attempt == 2:
                    raise RuntimeError("the screen cannot be read while it moves") from None
        turned = int(root.get("rotation", "0")) % 2 == 1
        found = [(node, [int(v) for v in re.findall(r"-?\d+", node.get("bounds", ""))]) for node in root.iter("node")]
        return turned, [(n, box) for n, box in found if len(box) == 4 and n.get("package") == a.package]

    def label(node):
        """Its own name, or the first one inside it: Compose puts the text of a button in a child."""
        return next((v for n in node.iter("node") for v in (n.get("content-desc"), n.get("text")) if v), "")

    def tap(what):
        found = [box for node, box in nodes()[1] if what in (node.get("text"), node.get("content-desc"))]
        if not found:
            raise RuntimeError(f"nothing on the screen is called {what!r}")
        x1, y1, x2, y2 = found[0]
        shell("input", "tap", str((x1 + x2) // 2), str((y1 + y2) // 2))

    def last(pattern, text):
        return re.findall(pattern, text)[-1]  # an override comes after the physical value

    check_unlocked()
    density = int(last(r"density: (\d+)", shell("wm", "density"))) / 160
    size = tuple(int(v) for v in last(r"size: (\d+)x(\d+)", shell("wm", "size")))
    shell("monkey", "-p", a.package, "-c", "android.intent.category.LAUNCHER", "1")
    time.sleep(SETTLE)
    small, outside, unread = [], [], []
    try:
        for step in steps:
            check_unlocked()
            if step.get("tap") is not None:
                tap(step["tap"])
            elif step.get("key") is not None:
                shell("input", "keyevent", str(int(step["key"])))
            elif step.get("swipe") is not None:
                shell("input", "swipe", *(str(int(v)) for v in step["swipe"]))
            time.sleep(SETTLE)
            (out / f"{step['name']}.png").write_bytes(adb("exec-out", "screencap", "-p"))
            try:
                turned, shown = nodes()
            except RuntimeError:
                unread.append(step["name"])
                continue
            wide, high = reversed(size) if turned else size
            for node, (x1, y1, x2, y2) in shown:
                if node.get("clickable") != "true":
                    continue
                entry = {"step": step["name"], "what": label(node)[:60], "dp": [round((x2 - x1) / density), round((y2 - y1) / density)]}
                if x1 < 0 or y1 < 0 or x2 > wide or y2 > high:
                    outside.append(entry)
                elif min(entry["dp"]) < MIN_DP:
                    small.append(entry)
    finally:
        shell("rm", "-f", DUMP)
    print(json.dumps({"shots": len(steps), "small": small[:40], "outside": outside[:40], "unread": unread}, ensure_ascii=False))


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(json.dumps({"error": str(e)[:300]}))
        sys.exit(1)
