#!/usr/bin/env python3
"""Find literal colours, shadows and gradients in lines added since a branch (icm/_rules/15 §7).

    python3 -I icm/_tools/check_ui.py --base main [--tokens PATH ...] [--root DIR]
Reads committed, staged, unstaged and untracked changes. Files given with --tokens (globs, relative to
the repository) may hold literals. A line with `ui-exception: reason` is skipped. Prints one JSON
object. Exit 0 when clean, 1 with findings, 2 when it could not run. Standard library only.
"""
import argparse
import json
import re
import subprocess
import sys
from fnmatch import fnmatch
from pathlib import Path

STYLE = {".css", ".scss", ".less"}
CODE = {".tsx", ".jsx", ".ts", ".js", ".mjs", ".vue", ".svelte", ".html", ".kt", ".swift", ".dart", ".xaml"}
SKIP = re.compile(r"(^|/)(node_modules|dist|build|vendor|tests?|androidTest|sharedTest|e2e|icm)/|\.(test|spec)\.")
SHOWN = 40

HEX = r"#(?:[0-9a-fA-F]{8}|[0-9a-fA-F]{6}|[0-9a-fA-F]{3,4})\b"
FUNC = r"\b(?:rgba?|hsla?|oklch|oklab|lab|lch)\(\s*[\d.]"
RULES = [
    ("literal colour", STYLE, re.compile(rf":[^{{}}]*(?:{HEX}|{FUNC})(?=[^{{]*(?:;|}}|$))")),
    ("literal colour", CODE, re.compile(rf"""["'`][^"'`]*(?:{HEX}|{FUNC})|\bColor\(\s*0x""")),
    ("shadow", STYLE, re.compile(r"\b(?:box|text)-shadow\s*:(?!\s*none)|\bdrop-shadow\(")),
    ("shadow", CODE, re.compile(r"\.shadow\(|\b(?:tonal|shadow)Elevation\s*=(?!\s*0(?:\.0)?\.dp)|\bboxShadow\s*:")),
    ("gradient", STYLE | CODE, re.compile(r"\b(?:linear|radial|conic)-gradient\(|\bBrush\.\w*[gG]radient\(")),
]


def git(root, *args):
    done = subprocess.run(["git", "-C", str(root), *args], capture_output=True, text=True, errors="replace")
    if done.returncode != 0:
        raise RuntimeError(done.stderr.strip().splitlines()[-1] if done.stderr.strip() else "git failed")
    return done.stdout


def added_lines(root, base):
    """(path, line number, text) of every line that the base does not have."""
    start = git(root, "merge-base", base, "HEAD").strip()
    path, number = None, 0
    diff = git(root, "-c", "core.quotePath=false", "diff", "--unified=0", "--no-color", "--no-ext-diff",
               "--src-prefix=a/", "--dst-prefix=b/", start)
    in_hunk = False
    for line in diff.splitlines():
        if line.startswith("diff --git "):
            path, in_hunk = None, False
        elif not in_hunk and line.startswith("+++ "):
            path = line[6:].rstrip("\t") if line.startswith("+++ b/") else None
        elif line.startswith("@@"):
            number, in_hunk = int(re.search(r"\+(\d+)", line).group(1)), True
        elif in_hunk and line.startswith("+"):
            if path:
                yield path, number, line[1:]
            number += 1
    for name in git(root, "ls-files", "-z", "--others", "--exclude-standard").split("\0"):
        if name and Path(name).suffix in STYLE | CODE:
            text = (root / name).read_text(encoding="utf-8", errors="replace")
            for at, line in enumerate(text.splitlines(), 1):
                yield name, at, line


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--base", required=True)
    ap.add_argument("--tokens", nargs="*", default=[])
    ap.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    args = ap.parse_args()
    found = []
    try:
        for path, number, line in added_lines(args.root, args.base):
            if SKIP.search(path) or "ui-exception:" in line or any(fnmatch(path, t) for t in args.tokens):
                continue
            for what, kinds, pattern in RULES:
                if Path(path).suffix in kinds and pattern.search(line):
                    found.append({"at": f"{path}:{number}", "what": what, "line": line.strip()[:100]})
    except (OSError, RuntimeError) as e:
        print(json.dumps({"error": str(e)}))
        return 2
    print(json.dumps({"ok": not found, "count": len(found), "findings": found[:SHOWN]}, ensure_ascii=False))
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
