#!/usr/bin/env python3
# name: android-shots
# summary: run the screen tests and take hub, setup and request pictures on a throwaway emulator (never a phone).
# params: --out <dir> [--sdk <dir>] [--jdk <dir>] [--port 5590] [--tests <class,...>] [--pictures <class#test,...>] [--steps <file>] [--height 1600] [--keep] [--work /var/tmp]
# effects: makes an emulator in a temporary folder, installs the debug apks on it alone, stops and removes it.
# --keep leaves the emulator for the next run on the same port, which uses it and, without --keep, removes it.
# --steps also walks through the app itself with the block phone-shots, on that emulator.
# example: python3 .blocks/android-shots.py --out /tmp/shots
# Build first: (cd android && ./gradlew :app:assembleDebug :app:assembleDebugAndroidTest)
import argparse, json, os, shutil, signal, subprocess, sys, time
from pathlib import Path

APP = "com.ghostdesk.android.debug"
ROOT = Path(__file__).resolve().parent.parent
# name, font scale; the screen is 360 dp wide
SIZES = [("360dp", "1.0"), ("font150", "1.5")]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--out", required=True)
    p.add_argument("--sdk", default=os.environ.get("ANDROID_HOME", str(Path.home() / "Android/Sdk")))
    p.add_argument("--jdk", default=os.environ.get("JAVA_HOME", str(Path.home() / "Android/jdk")))
    p.add_argument("--port", type=int, default=5590)
    p.add_argument("--tests", default="com.ghostdesk.android.AccountScreensTest,com.ghostdesk.android.NearbyDialogTest")
    p.add_argument("--pictures", default="com.ghostdesk.android.AccountScreensTest#pictures", help="run again at font scale 1.5")
    p.add_argument("--steps", help="JSON steps for phone-shots")
    p.add_argument("--height", type=int, default=1600, help="pixels, two for one dp; the width is 720")
    p.add_argument("--keep", action="store_true", help="leave the emulator running for the next run")
    p.add_argument("--work", default="/var/tmp", help="needs 8 GB free; /tmp is often too small")
    a = p.parse_args()
    sdk, out = Path(a.sdk), Path(a.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    apks = ROOT / "android/app/build/outputs/apk"
    images = sorted(sdk.glob("system-images/*/*/x86_64"))
    if not images:
        raise RuntimeError("no x86_64 system image")
    image = ";".join(images[-1].relative_to(sdk).parts)
    home = Path(a.work) / f"gd-avd-{a.port}"
    running = (home / "pid").exists() and Path(f"/proc/{(home / 'pid').read_text()}").exists()
    if not running:
        shutil.rmtree(home, ignore_errors=True)
        home.mkdir()
    env = dict(os.environ, TMPDIR=str(home), ANDROID_AVD_HOME=str(home), JAVA_HOME=a.jdk, ANDROID_HOME=str(sdk))
    serial = f"emulator-{a.port}"

    def adb(*args, timeout=600):
        return subprocess.run([str(sdk / "platform-tools/adb"), "-s", serial, *args], env=env, timeout=timeout,
                              capture_output=True, text=True, check=True).stdout

    try:
        if not running:
            avdmanager = next(sdk.glob("cmdline-tools/*/bin/avdmanager"))
            subprocess.run([str(avdmanager), "create", "avd", "-n", "shots", "-k", image], env=env, input="no\n",
                           text=True, capture_output=True, check=True)
            config = home / "shots.avd/config.ini"
            keep = [l for l in config.read_text().splitlines() if not l.startswith(("hw.lcd.", "hw.ramSize", "skin.", "disk.dataPartition.size"))]
            keep += ["hw.lcd.width=720", "hw.lcd.height=1600", "hw.lcd.density=320", "hw.ramSize=3072", "disk.dataPartition.size=2G"]
            config.write_text("\n".join(keep) + "\n")
            emulator = subprocess.Popen(
                [str(sdk / "emulator/emulator"), "-avd", "shots", "-port", str(a.port), "-no-window", "-no-audio",
                 "-no-boot-anim", "-no-snapshot", "-gpu", "swiftshader_indirect"],
                env=env, stdout=(out / "emulator.log").open("w"), stderr=subprocess.STDOUT, start_new_session=True)
            (home / "pid").write_text(str(emulator.pid))
            end = time.time() + 420
            while True:
                if emulator.poll() is not None or time.time() > end:
                    raise RuntimeError("the emulator did not start, see emulator.log")
                try:
                    if adb("shell", "getprop", "sys.boot_completed", timeout=10).strip() == "1":
                        break
                except (subprocess.CalledProcessError, subprocess.TimeoutExpired):
                    pass
                time.sleep(3)
            time.sleep(20)  # the launcher settles
            adb("shell", "settings", "put", "global", "window_animation_scale", "0")
            adb("shell", "settings", "put", "global", "animator_duration_scale", "0")
            adb("shell", "settings", "put", "global", "transition_animation_scale", "0")
            adb("shell", "settings", "put", "secure", "immersive_mode_confirmations", "confirmed")
            adb("shell", "settings", "put", "secure", "show_ime_with_hard_keyboard", "1")
        adb("shell", "wm", "size", f"720x{a.height}")
        adb("shell", "rm", "-rf", f"/sdcard/Android/data/{APP}/files/pictures")
        adb("install", "-r", "-g", str(apks / "debug/app-debug.apk"))
        adb("install", "-r", "-g", str(apks / "androidTest/debug/app-debug-androidTest.apk"))
        runner = f"{APP}.test/androidx.test.runner.AndroidJUnitRunner"
        failures, ran = [], []
        for name, scale in SIZES:
            adb("shell", "settings", "put", "system", "font_scale", scale)
            time.sleep(3)
            tests = a.tests if scale == "1.0" else a.pictures
            text = adb("shell", "am", "instrument", "-w", "-e", "pictures", name, "-e", "class", tests, runner)
            (out / f"tests-{name}.log").write_text(text)
            ok = [l for l in text.splitlines() if l.startswith("OK (")]
            ran += ok
            if not ok:
                failures.append(name)
        walked = None
        if a.steps:
            adb("shell", "settings", "put", "system", "font_scale", "1.0")
            done = subprocess.run(
                [sys.executable, str(ROOT / ".blocks/phone-shots.py"), "--serial", serial, "--package", APP, "--steps", a.steps,
                 "--out", str(out / "walk"), "--adb", str(sdk / "platform-tools/adb")],
                env=env, capture_output=True, text=True)
            walked = json.loads(done.stdout or "{}")
            if done.returncode:
                failures.append("steps")
        if failures:
            (out / "logcat.log").write_text(adb("logcat", "-b", "all", "-d", "-t", "6000"))
        adb("pull", f"/sdcard/Android/data/{APP}/files/pictures/.", str(out))
        pictures = sorted(f.name for f in out.glob("*.png"))
        print(json.dumps({"ok": not failures, "tests": ran, "failed": failures, "pictures": len(pictures),
                          "walk": walked, "out": str(out)}))
        return 1 if failures else 0
    finally:
        if not a.keep and (home / "pid").exists():
            pid = int((home / "pid").read_text())
            try:
                os.kill(pid, signal.SIGTERM)
                for _ in range(60):
                    time.sleep(1)
                    if not running and emulator.poll() is not None or not Path(f"/proc/{pid}").exists():
                        break
                else:
                    os.kill(pid, signal.SIGKILL)
            except ProcessLookupError:
                pass
        if not a.keep:
            shutil.rmtree(home, ignore_errors=True)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as e:
        detail = getattr(e, "stderr", None) or ""
        print(json.dumps({"error": f"{e} {detail}"[:600]}))
        sys.exit(1)
