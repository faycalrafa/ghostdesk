#!/usr/bin/env python3
"""
name: desktop-start
summary: Start the built desktop app in Electron against a fake host with its own key and profile, take a picture and check the page's walls (no Node, no network, no key; camera and screen refused unless a call is on). Never talks to the installed GhostDesk.
params: --out FILE.png (required), --state FILE (JSON {"hub","nearby","status"}; default an empty host), --call open|ringing_out (the host says a call is on: camera and screen then open), --electron PATH (default desktop/node_modules/electron/dist/electron), --packaged (PATH is the program of an unpacked ghostdesk-desktop, which has the app in itself), --sandbox PATH (setuid helper, default that of Google Chrome), --down (no host answers), --js CODE (runs in the page before the picture), --close (closes the window at the end and says whether the app ended by itself)
effects: read, exec, writes --out only; the window is drawn off screen
example: python3 .blocks/desktop-start.py --out /tmp/start.png
"""
import argparse, base64, http.server, json, os, subprocess, sys, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
from e2e.smoke.cdp import CDPClient

KEY = "5a" * 32
EMPTY = {
    "hub": {"version": 1, "self": {"name": "studio", "code": "K7QF-2M9D"}, "devices": [], "prompts": [], "services": {}},
    "nearby": {"visible": True, "name": "studio", "code": "K7QF-2M9D", "account": None, "suggestedUser": "", "setupDone": True,
               "who": "everyone", "pairedDevices": [], "pairing": None, "devices": [], "transfers": [], "access": []},
    "status": {"name": "studio", "version": "2.3.0", "sessions": [], "displays": [], "connections": 0, "update": {"current": "2.3.0", "state": "idle"}},
}
WALLS = """(async () => { window.__blocked = []; addEventListener('securitypolicyviolation', (e) => __blocked.push(e.effectiveDirective)); return {
  url: location.href, node: typeof require + ' ' + typeof process + ' ' + typeof Buffer, bridge: Object.keys(window.ghostdesk).sort().join(' '),
  network: await new Promise((done) => { const x = new XMLHttpRequest(); x.onload = () => done('open'); x.onerror = () => done('closed'); // the page replaces fetch by itself
    try { x.open('GET', 'http://127.0.0.1:PORT/api/status'); x.send(); } catch { done('closed'); } }),
  inline: (() => { const s = document.createElement('script'); s.textContent = 'window.__inline = 1'; document.body.append(s); return window.__inline ? 'runs' : 'blocked'; })(),
  key: document.documentElement.outerHTML.includes('KEY') ? 'visible' : 'hidden',
  unknown: await window.ghostdesk.call('../status').then(() => 'answered', (e) => e.message),
  camera: await navigator.mediaDevices.getUserMedia({audio: true}).then(() => 'allowed', (e) => e.name),
  screen: await navigator.mediaDevices.getDisplayMedia({video: true}).then(() => 'allowed', (e) => e.name),
  policy: __blocked.join(' '), text: document.body.innerText.slice(0, 300)}; })()"""


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--out", required=True)
    p.add_argument("--state")
    p.add_argument("--electron", default=str(ROOT / "desktop/node_modules/electron/dist/electron"))
    p.add_argument("--packaged", action="store_true")
    p.add_argument("--sandbox", default="/opt/google/chrome/chrome-sandbox")
    p.add_argument("--down", action="store_true")
    p.add_argument("--js", default="")
    p.add_argument("--close", action="store_true")
    p.add_argument("--call", choices=["open", "ringing_out"])
    a = p.parse_args()
    state = {**EMPTY, **(json.loads(Path(a.state).read_text()) if a.state else {})}
    if a.call:
        still = {"mic": False, "cam": False, "screen": False, "w": 0, "h": 0}
        call = {"state": a.call, "id": "1" * 16, "mode": "call", "contact": "a" * 32, "name": "Karim", "device": "a" * 32, "incoming": False,
                "since": int(time.time() * 1000), "media": still, "theirs": still, "why": "", "ice": [], "seq": 0, "signals": []}
        state = {**state, "hub": {**state["hub"], "services": {**state["hub"]["services"], "call": call}}}
    seen = {"requests": 0, "badKey": 0, "badOrigin": 0, "posts": []}

    class Host(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args): pass

        def reply(self):
            seen["requests"] += 1
            seen["badKey"] += self.headers.get("X-GhostDesk-Local") != KEY
            seen["badOrigin"] += self.headers.get("Origin") != f"http://127.0.0.1:{port}"
            path = self.path
            answer = {}
            if self.command == "GET":
                answer = state["hub"] if path.startswith("/api/hub/state") else state["nearby"] if path.startswith("/api/nearby") else state["status"]
                if path.startswith("/api/hub/state") and not path.endswith("since=0"): time.sleep(5)
            else:
                raw = self.rfile.read(int(self.headers.get("Content-Length") or 0))
                seen["posts"].append([path, json.loads(raw or b"{}")])
            body = json.dumps(answer).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        do_GET = do_POST = do_DELETE = reply

    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Host)
    server.daemon_threads, server.handle_error = True, lambda *_: None
    port = server.server_address[1]
    if a.down: server.server_close()
    else: threading.Thread(target=server.serve_forever, daemon=True).start()
    proc = None
    with tempfile.TemporaryDirectory(prefix="desktop-start-", ignore_cleanup_errors=True) as td:
        home = Path(td)
        (home / "local.key").write_text(KEY + "\n")
        env = {k: v for k, v in os.environ.items() if k not in ("WAYLAND_DISPLAY", "DISPLAY", "ELECTRON_RUN_AS_NODE")}
        env.update(XDG_CONFIG_HOME=td, GHOSTDESK_SETTINGS_PATH=str(home / "settings.json"), GHOSTDESK_DESKTOP_PORT=str(port), LANG="en_US.UTF-8")
        if Path(a.sandbox).exists(): env["CHROME_DEVEL_SANDBOX"] = a.sandbox
        profile, log = home / "profile", home / "log"
        try:
            with log.open("wb") as err:
                proc = subprocess.Popen([a.electron, "--ozone-platform=headless", "--disable-gpu", f"--user-data-dir={profile}",
                                         "--remote-debugging-port=0", *([] if a.packaged else [str(ROOT / "desktop")])], env=env, stdin=subprocess.DEVNULL, stdout=err, stderr=err)
            until = time.monotonic() + 20
            while not (profile / "DevToolsActivePort").is_file():
                if proc.poll() is not None or time.monotonic() > until:
                    raise RuntimeError("Electron did not start: " + log.read_text(errors="replace")[-600:])
                time.sleep(0.1)
            debug, path = (profile / "DevToolsActivePort").read_text().split()[:2]
            cdp = CDPClient(f"ws://127.0.0.1:{debug}{path}", timeout=15.0, handshake_timeout=15.0)
            page = None
            while not page and time.monotonic() < until:
                page = next((t for t in cdp.call("Target.getTargets")["targetInfos"] if t["type"] == "page"), None)
                time.sleep(0.2)
            sid = cdp.call("Target.attachToTarget", {"targetId": page["targetId"], "flatten": True})["sessionId"]
            time.sleep(2)
            if a.js: cdp.evaluate("(()=>{" + a.js + ";return true})()", sid); time.sleep(0.8)
            walls = cdp.call("Runtime.evaluate", {"expression": WALLS.replace("PORT", str(port)).replace("KEY", KEY), "awaitPromise": True, "returnByValue": True, "userGesture": True}, session_id=sid)
            png = cdp.call("Page.captureScreenshot", {"format": "png"}, session_id=sid)["data"]
            Path(a.out).write_bytes(base64.b64decode(png))
            ended = None
            if a.close:
                cdp.call("Target.closeTarget", {"targetId": page["targetId"]})
                try: ended = proc.wait(timeout=6)
                except subprocess.TimeoutExpired: ended = "still running"
            cdp.close()
            said = log.read_text(errors="replace")
        finally:
            if proc:
                proc.terminate()
                try: proc.wait(timeout=5)
                except subprocess.TimeoutExpired: proc.kill()
            if not a.down: server.shutdown()
    print(json.dumps({"out": a.out, "page": walls["result"].get("value") or walls, "host": {**seen, "posts": seen["posts"][:8]}, "keyInLog": KEY in said, **({"ended": ended} if a.close else {})}, ensure_ascii=False))


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(json.dumps({"error": f"{type(e).__name__}: {e}"})); sys.exit(1)
