#!/usr/bin/env python3
"""
name: live-fps
summary: Run a built host on a test port, view it in headless Chrome, and measure the encoded frame rate per quality on a still and a moving screen.
params: --bin PATH (required), --port N (default 17581), --seconds N (default 8), --qualities id,... (default 720p-30,720p-60,1080p-60,saver)
effects: read, exec; captures this desktop to a local headless browser only, opens a small moving window for the moving runs
example: python3 .blocks/live-fps.py --bin linux/build-full/ghostdesk --qualities 720p-30
"""
import argparse, json, secrets, socket, subprocess, sys, tempfile, time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
from e2e.smoke.cdp import CDPClient
from e2e.smoke.web_harness import find_chrome, launch_chrome, open_cdp_target

PRELOAD = """(() => { const f = window.fetch.bind(window); window.fetch = async (...a) => { if (String(a[0]?.url || a[0]).includes('/api/offer')) window.__offer = 'waiting'; const r = await f(...a); if (String(a[0]?.url || a[0]).includes('/api/offer')) window.__offer = r.status + ' ' + (r.ok ? '' : await r.clone().text());
try { if (String(a[0]?.url || a[0]).includes('/api/offer') && r.ok) window.__sid = (b => b.sessionID || b.id)(await r.clone().json()); } catch {} return r; }; })();"""
MOVE = "<style>body{margin:0;background:#111}i{position:absolute;width:80px;height:80px;background:#5b8bd6;animation:m .7s linear infinite alternate}@keyframes m{to{left:300px;background:#d65b5b}}</style><i></i>"


def frames(cdp, sid):
    r = cdp.evaluate("fetch('/api/sessions/' + window.__sid + '/stats').then(r => r.json()).then(s => ({n: s.framesEncoded, w: s.frameWidth, h: s.frameHeight, e: s.error, enc: s.encoderImplementation, t: performance.now()}))", sid)
    if not r or r.get("n") is None: raise RuntimeError(f"no stats: {r}")
    return r


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--bin", required=True); p.add_argument("--port", type=int, default=17581)
    p.add_argument("--seconds", type=float, default=8); p.add_argument("--qualities", default="720p-30,720p-60,1080p-60,saver")
    a = p.parse_args()
    out, procs, token = {}, [], secrets.token_hex(16)  # throwaway, dies with the test host
    with tempfile.TemporaryDirectory(prefix="live-fps-", ignore_cleanup_errors=True) as td:
        td = Path(td); (td / "p").mkdir()
        env = {"GHOSTDESK_SETTINGS_PATH": str(td / "settings.json"), "GHOSTDESK_NO_OTA_REEXEC": "1", "GHOSTDESK_OTA_DIR": str(td / "ota")}
        unit = f"ghostdesk-live-fps-{a.port}"
        log = open(td / "host.log", "w+")
        try:
            # Its own user service: the portal ties the saved screen-share consent to the app, not to our caller.
            procs.append(subprocess.Popen(["systemd-run", "--user", "--wait", "--pipe", "--collect", "-q", f"--unit={unit}", *[f"--setenv={k}={v}" for k, v in env.items()], str(Path(a.bin).resolve()), "up", "--foreground", "--port", str(a.port), "--direct", "--token", token, "--no-serve", "--no-qr", "--web-dir", str(ROOT / "web")], stdout=log, stderr=log))
            url = f"http://127.0.0.1:{a.port}"
            for _ in range(50):
                try: socket.create_connection(("127.0.0.1", a.port), 1).close(); break
                except OSError: time.sleep(0.2)
            else: raise RuntimeError("host did not start: " + (td / "host.log").read_text().replace(token, "***")[-400:])
            chrome, ws = launch_chrome(find_chrome(), td / "p"); procs.append(chrome)
            cdp = CDPClient(ws, timeout=20.0, handshake_timeout=15.0)
            _, sid = open_cdp_target(cdp)
            # A desktop viewer never asks for more than its own screen; the default headless one would cap 1080p.
            cdp.call("Emulation.setDeviceMetricsOverride", {"width": 1920, "height": 1200, "screenWidth": 1920, "screenHeight": 1200, "deviceScaleFactor": 1, "mobile": False}, session_id=sid)
            cdp.call("Page.addScriptToEvaluateOnNewDocument", {"source": PRELOAD + "localStorage.setItem('ghostdesk.quality','720p-30');"}, session_id=sid)
            cdp.call("Network.setCookie", {"name": "tr_auth", "value": token, "url": url}, session_id=sid)
            cdp.call("Page.navigate", {"url": url + "/"}, session_id=sid)
            for _ in range(60):
                if cdp.evaluate("!!window.__sid && document.querySelector('video').videoWidth > 0", sid): break
                time.sleep(0.25)
            else:
                why = cdp.evaluate("(async()=>{const s=window.__sid?await fetch('/api/sessions/'+window.__sid+'/stats').then(r=>r.json()):null;const d=await fetch('/api/status').then(r=>r.json());return {offer:window.__offer,sid:!!window.__sid,title:document.getElementById('connectionTitle').textContent,frames:s?.framesEncoded,error:s?.error,last:d.lastSessionError,sessions:d.activeSessions??d.sessions?.length}})()", sid)
                raise RuntimeError("no picture: " + json.dumps(why) + " | " + (td / "host.log").read_text().replace(token, "***")[-300:])
            (td / "m.html").write_text(MOVE)
            for moving in (False, True):
                if moving:
                    procs.append(subprocess.Popen([find_chrome(), f"--user-data-dir={td / 'm'}", "--no-first-run", "--window-size=420,200", f"--app=file://{td / 'm.html'}"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)); time.sleep(3)
                for q in a.qualities.split(","):
                    cdp.evaluate(f"window.dispatchEvent(new CustomEvent('ghostdesk:quality', {{detail: '{q}'}}))", sid); time.sleep(2)
                    s = frames(cdp, sid); time.sleep(a.seconds); e = frames(cdp, sid)
                    out[f"{q} {'moving' if moving else 'still'}"] = {"fps": round((e["n"] - s["n"]) * 1000 / (e["t"] - s["t"]), 1), "size": f"{e['w']}x{e['h']}", "shown": cdp.evaluate("document.getElementById('toolbarStatsText').textContent", sid), "error": e["e"]}
            out["encoder"] = e["enc"]
            cdp.close()
        finally:
            subprocess.run(["systemctl", "--user", "stop", unit], capture_output=True)
            for x in reversed(procs):
                x.terminate()
                try: x.wait(timeout=6)
                except subprocess.TimeoutExpired: x.kill()
    print(json.dumps(out, ensure_ascii=False))


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(json.dumps({"error": f"{type(e).__name__}: {e}"})); sys.exit(1)
