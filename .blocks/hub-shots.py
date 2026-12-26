#!/usr/bin/env python3
"""
name: hub-shots
summary: Open the local hub page in headless Chrome over a mock hub API; save PNGs, report page errors, overflow, small remote buttons and the posts made.
params: --out DIR (required), --state FILE (JSON of /api/hub/state), --steps FILE (JSON list of [name, javascript]), --sizes WxH,... (default 360x740,1280x800), --page PATH (another page of web/, such as /pad/index.html)
effects: read, exec, writes PNGs to --out only
example: python3 .blocks/hub-shots.py --out /tmp/shots --state state.json --steps steps.json
"""
import argparse, base64, functools, http.server, json, sys, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
from e2e.smoke.cdp import CDPClient
from e2e.smoke.web_harness import find_chrome, launch_chrome, open_cdp_target

AUDIT = """(() => ({errors: window.__errors, overflow: document.documentElement.scrollWidth > innerWidth,
small: [...document.querySelectorAll('.remote button')].filter(e => e.checkVisibility())
 .map(e => e.getBoundingClientRect()).filter(r => r.width < 47.5 || r.height < 47.5).length}))()"""


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--out", required=True)
    p.add_argument("--state", required=True)
    p.add_argument("--steps", required=True)
    p.add_argument("--sizes", default="360x740,1280x800")
    p.add_argument("--page", default="/hub/index.html")
    a = p.parse_args()
    state = json.loads(Path(a.state).read_text())
    steps = json.loads(Path(a.steps).read_text())
    posts = []

    class Handler(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *args): pass

        def reply(self):
            body = json.dumps(state if self.command == "GET" else {}).encode()
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            if not self.path.startswith("/api/"):
                return super().do_GET()
            if "since=0" not in self.path:
                time.sleep(1)
            self.reply()

        def do_POST(self):
            raw = self.rfile.read(int(self.headers.get("Content-Length") or 0))
            posts.append([self.path.removeprefix("/api/hub/"), json.loads(raw or b"{}")])
            self.reply()

    out = Path(a.out); out.mkdir(parents=True, exist_ok=True)
    result, proc = {}, None
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Handler, directory=str(ROOT / "web")))
    server.daemon_threads = True
    server.handle_error = lambda *_: None  # the page leaves its waiting request behind
    threading.Thread(target=server.serve_forever, daemon=True).start()
    with tempfile.TemporaryDirectory(prefix="hub-shots-", ignore_cleanup_errors=True) as td:
        try:
            proc, ws = launch_chrome(find_chrome(), Path(td))
            cdp = CDPClient(ws, timeout=15.0, handshake_timeout=15.0)
            for size in a.sizes.split(","):
                w, h = map(int, size.split("x"))
                _, sid = open_cdp_target(cdp)
                cdp.call("Emulation.setDeviceMetricsOverride", {"width": w, "height": h, "deviceScaleFactor": 1, "mobile": w < 900}, session_id=sid)
                cdp.call("Page.addScriptToEvaluateOnNewDocument", {"source": "window.__errors=[];addEventListener('error',e=>__errors.push(String(e.message)));addEventListener('unhandledrejection',e=>__errors.push(String(e.reason)));"}, session_id=sid)
                device = state["devices"][0]["id"]
                cdp.call("Page.navigate", {"url": f"http://127.0.0.1:{server.server_address[1]}{a.page}#device={device}"}, session_id=sid)
                time.sleep(1.5)
                for name, js in steps:
                    posts.clear()
                    cdp.evaluate("(()=>{" + js + ";return true})()", sid)
                    time.sleep(0.7)
                    png = cdp.call("Page.captureScreenshot", {"format": "png"}, session_id=sid)["data"]
                    (out / f"{name}-{size}.png").write_bytes(base64.b64decode(png))
                    result[f"{name}-{size}"] = {**cdp.evaluate(AUDIT, sid), "posts": posts[:6]}
            cdp.close()
        finally:
            if proc: proc.terminate(); proc.wait(timeout=5)
            server.shutdown()
    print(json.dumps({"out": str(out), "shots": len(result), "audit": result}, ensure_ascii=False))


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(json.dumps({"error": f"{type(e).__name__}: {e}"})); sys.exit(1)
