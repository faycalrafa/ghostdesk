#!/usr/bin/env python3
"""
name: desktop-deb
summary: Check a built ghostdesk-desktop package (sandbox helper, name, languages, licences, no development files), then install, upgrade, abort and remove its scripts and menu entries in a temporary root and check that the diversion leaves nothing behind.
params: --deb FILE (required), --extract DIR (also unpack the whole package there, to start it with desktop-start --electron)
effects: read, exec (dpkg, dpkg-deb, fakeroot); never touches the installed packages
example: python3 .blocks/desktop-deb.py --deb dist/ghostdesk-desktop_2.3.0_amd64.deb
"""
import argparse, json, os, shutil, subprocess, sys, tempfile
from pathlib import Path

LIB = "usr/lib/ghostdesk-desktop"
MENU = "usr/share/applications"
LOCALES = {"en-US", "en-GB", "zh-CN", "zh-TW", "ja", "ko", "de", "fr", "es", "es-419", "pt-BR", "pt-PT"}
wrong = []


def check(ok, what):
    if not ok: wrong.append(what)


def run(*args, **more):
    done = subprocess.run([str(a) for a in args], capture_output=True, text=True, timeout=300, **more)
    if done.returncode: raise RuntimeError(f"{args[0]}: {(done.stderr or done.stdout)[-400:]}")
    return done.stdout


def contents(deb):
    found = {}
    for line in run("dpkg-deb", "-c", deb).splitlines():
        mode, owner, size, _, _, name = line.split(None, 5)
        name, _, target = name.partition(" -> ")
        found[name.removeprefix("./").rstrip("/")] = (mode, owner, int(size), target)
    return found


def inspect(deb):
    files = contents(deb)
    mode = lambda name: files.get(name, ("missing",))[0]
    check(mode(f"{LIB}/chrome-sandbox") == "-rwsr-xr-x", f"chrome-sandbox is {mode(f'{LIB}/chrome-sandbox')}")
    check(all(owner == "root/root" for _, owner, _, _ in files.values()), "a file is not root's")
    special = [n for n, (m, *_) in files.items() if ("s" in m[1:] or "t" in m[1:] or m[8] == "w") and m[0] != "l"]
    check(special == [f"{LIB}/chrome-sandbox"], f"special modes: {special}")
    check(mode(f"{LIB}/ghostdesk-desktop") == "-rwxr-xr-x", "the program is missing")
    check(files.get("usr/bin/ghostdesk-desktop", ("",) * 4)[3] == "../lib/ghostdesk-desktop/ghostdesk-desktop", "no link in /usr/bin")
    for name in ("package.json", "dist/main.cjs", "dist/preload.cjs", "dist/ui/index.html"):
        check(f"{LIB}/resources/app/{name}" in files, f"{name} is missing")
    for name in ("LICENSE.electron", "LICENSES.chromium.html.gz", "LICENSE.react", "copyright"):
        check(f"usr/share/doc/ghostdesk-desktop/{name}" in files, f"{name} is missing")
    extra = [n for n in files if "node_modules" in n or n.endswith((".map", ".asar", "/electron"))]
    check(not extra, f"does not belong here: {extra[:5]}")
    locales = {Path(n).stem for n in files if n.startswith(f"{LIB}/locales/")}
    check(locales == LOCALES, f"languages: {sorted(locales ^ LOCALES)}")
    return sum(size for _, _, size, _ in files.values())


def small(source, target, name, version, scripts):
    """A package with the menu entries and scripts only: the rest takes a minute to pack and changes nothing here."""
    (target / "DEBIAN").mkdir(parents=True)
    (target / MENU).mkdir(parents=True)
    for entry in (source / MENU).glob("*.desktop"): shutil.copy(entry, target / MENU)
    for script in scripts: shutil.copy(source / "DEBIAN" / script, target / "DEBIAN")
    (target / "DEBIAN/control").write_text(f"Package: {name}\nVersion: {version}\nArchitecture: all\nMaintainer: test <test@invalid>\nDescription: test\n")
    deb = target.with_suffix(".deb")
    run("dpkg-deb", "--build", "--root-owner-group", target, deb)
    return deb


def scripts(deb, td):
    full, host, root = td / "full", td / "host", td / "root"
    (full / MENU).mkdir(parents=True)
    run("dpkg-deb", "-e", deb, full / "DEBIAN")
    tar = subprocess.Popen(["dpkg-deb", "--fsys-tarfile", str(deb)], stdout=subprocess.PIPE)
    run("tar", "-x", "-C", full, "--wildcards", f"./{MENU}/*", stdin=tar.stdout)
    tar.stdout.close(); tar.wait()
    (host / MENU).mkdir(parents=True)
    (host / MENU / "ghostdesk.desktop").write_text("[Desktop Entry]\nName=host 1\n")
    hosts = [small(host, td / "h1", "ghostdesk", "1", [])]
    (host / MENU / "ghostdesk.desktop").write_text("[Desktop Entry]\nName=host 2\n")
    hosts.append(small(host, td / "h2", "ghostdesk", "2", []))
    apps = [small(full, td / f"a{v}", "ghostdesk-desktop", v, ["preinst", "postrm"]) for v in "12"]
    # Its first script succeeds and then the unpacking fails: another package owns a file of it.
    (full / MENU / "taken.desktop").write_text("x")
    blocked = small(full, td / "a3", "ghostdesk-desktop", "3", ["preinst", "postrm"])
    shutil.rmtree(host / MENU); (host / MENU).mkdir()
    (host / MENU / "taken.desktop").write_text("y")
    other = small(host, td / "o1", "other", "1", [])

    (root / "var/lib/dpkg/updates").mkdir(parents=True)
    (root / "var/lib/dpkg/info").mkdir()
    (root / "var/lib/dpkg/status").touch()
    env = {**os.environ, "PATH": os.environ["PATH"] + ":/usr/sbin:/sbin", "LC_ALL": "C"}
    def dpkg(*args, fails=False):
        done = subprocess.run(["fakeroot", "dpkg", f"--root={root}", "--force-script-chrootless", "--force-not-root", *map(str, args)],
                              capture_output=True, text=True, env=env, timeout=300)
        if bool(done.returncode) != fails: raise RuntimeError(f"dpkg {args[0]}: {(done.stderr or done.stdout)[-400:]}")
    def menu(what, visible, aside=None):
        names = sorted(p.name for p in (root / MENU).iterdir() if p.name != "taken.desktop") if (root / MENU).is_dir() else []
        want = sorted((["ghostdesk-desktop.desktop", "ghostdesk.desktop"] if visible == "app" else ["ghostdesk.desktop"] if visible else []) + (["ghostdesk.desktop.distrib"] if aside else []))
        check(names == want, f"{what}: {names}")
        if names != want: return
        read = lambda name: (root / MENU / name).read_text()
        if visible == "app": check("NoDisplay=true" in read("ghostdesk.desktop"), f"{what}: the panel's entry is shown")
        elif visible: check(f"Name={visible}\n" in read("ghostdesk.desktop"), f"{what}: wrong entry")
        if aside: check(f"Name={aside}\n" in read("ghostdesk.desktop.distrib"), f"{what}: wrong entry set aside")
        diverted = "ghostdesk" in ((root / "var/lib/dpkg/diversions").read_text() if (root / "var/lib/dpkg/diversions").exists() else "")
        check(diverted == (visible == "app"), f"{what}: diversion {'left behind' if diverted else 'missing'}")

    dpkg("-i", hosts[0]); menu("host", "host 1")
    dpkg("-i", apps[0]); menu("install", "app", "host 1")
    dpkg("-i", hosts[1]); menu("host upgraded", "app", "host 2")
    dpkg("-i", apps[1]); menu("upgrade", "app", "host 2")
    dpkg("-r", "ghostdesk-desktop"); menu("remove", "host 2")
    dpkg("-i", apps[1]); dpkg("-P", "ghostdesk-desktop"); menu("purge", "host 2")
    dpkg("-i", other); dpkg("-i", blocked, fails=True); menu("failed install", "host 2")
    dpkg("-i", apps[0]); dpkg("-i", blocked, fails=True); menu("failed upgrade", "app", "host 2")
    dpkg("-r", "ghostdesk-desktop", "ghostdesk"); menu("both removed", None)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--deb", required=True)
    p.add_argument("--extract")
    a = p.parse_args()
    size = inspect(a.deb)
    with tempfile.TemporaryDirectory(prefix="desktop-deb-") as td: scripts(Path(a.deb).resolve(), Path(td))
    if a.extract: run("dpkg-deb", "-x", a.deb, a.extract)
    if wrong: raise RuntimeError("; ".join(wrong))
    print(json.dumps({"ok": True, "bytes": Path(a.deb).stat().st_size, "installed": size, "depends": run("dpkg-deb", "-f", a.deb, "Depends").strip()}))


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(json.dumps({"error": f"{type(e).__name__}: {e}"})); sys.exit(1)
