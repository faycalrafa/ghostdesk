#!/usr/bin/env python3
"""
name: desktop-shots
summary: Open the built page of the desktop app in headless Chrome with a fake window.ghostdesk; save PNGs, report page errors, overflow, targets below 44 px, pages that scroll, and the calls made.
params: --out DIR (required), --state FILE (default desktop/test/sample-state.json), --steps FILE (JSON list of [name, javascript]; default one picture), --sizes WxH,... (default 1180x760,420x640), --lang TAG (default en-US), --picture FILE.png (what the fake host answers for a screen)
effects: read, exec, writes PNGs to --out only. In a step: tap('text or label'), type('text'), push({part of the state}), app (the state)
example: python3 .blocks/desktop-shots.py --out /tmp/shots --steps steps.json
"""
import argparse, base64, functools, http.server, json, sys, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
from e2e.smoke.cdp import CDPClient
from e2e.smoke.web_harness import find_chrome, launch_chrome, open_cdp_target

POLICY = ("default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' blob: data:; font-src 'self'; "
          "connect-src 'none'; base-uri 'none'; form-action 'none'")
FAKE = """
window.__errors = []; window.__calls = [];
addEventListener('error', (e) => __errors.push(String(e.message)));
addEventListener('unhandledrejection', (e) => __errors.push(String(e.reason)));
addEventListener('securitypolicyviolation', (e) => __errors.push('policy: ' + e.violatedDirective + ' ' + e.blockedURI));
window.app = STATE;
const listeners = new Set();
const emit = () => { const copy = structuredClone(app); for (const fn of listeners) fn(copy); };
const merge = (to, from) => { for (const [k, v] of Object.entries(from)) {
  if (v && typeof v === 'object' && !Array.isArray(v) && to[k] && typeof to[k] === 'object' && !Array.isArray(to[k])) merge(to[k], v); else to[k] = v; } };
window.push = (part) => { merge(app, part); emit(); };
const PICTURE = 'PNG';
window.ghostdesk = {
  call: async (name, ...values) => { __calls.push([name, ...values]); return name === 'screenShoot' ? {channel: 'c0ffee00c0ffee00'} : {ok: true}; },
  onState: (fn) => { listeners.add(fn); setTimeout(emit, 0); return () => listeners.delete(fn); },
  pickFiles: async () => { __calls.push(['pickFiles']); return ['/home/karim/Films/Holiday.mp4']; },
  pickFolder: async () => { __calls.push(['pickFolder']); return '/home/karim/Pictures/Lisbon'; },
  pathOf: (file) => '/home/karim/' + file.name, copy: async (text) => { __calls.push(['copy', text]); },
  picture: async (channel) => { __calls.push(['picture', channel]); return Uint8Array.from(atob(PICTURE), (c) => c.charCodeAt(0)); },
  media: async (contact, message) => { __calls.push(['media', message]); return Uint8Array.from(atob(PICTURE), (c) => c.charCodeAt(0)); },
  face: async (person) => { __calls.push(['face', person]); return Uint8Array.from(atob(PICTURE), (c) => c.charCodeAt(0)); },
  sendPhoto: async (contact, bytes, info) => { __calls.push(['sendPhoto', bytes.length, info.w, info.h]); },
  copyPicture: async (b) => { __calls.push(['copyPicture', b.length]); }, savePicture: async (b, n) => { __calls.push(['savePicture', b.length, n]); return true; },
};
const shown = (e) => e.checkVisibility() && e.getBoundingClientRect().width > 0;
window.tap = (what) => {
  const all = [...document.querySelectorAll('button, label, summary, a, [role=tab]')].filter(shown).reverse();
  const words = (e) => [e.textContent.trim(), e.getAttribute('aria-label'), e.querySelector('.rowTitle, .buttonText, .railLabel')?.textContent];
  const hit = all.find((e) => words(e).includes(what)) ?? all.find((e) => e.textContent.includes(what));
  if (!hit) throw new Error('nothing to tap: ' + what);
  hit.click();
};
window.type = (text) => {
  const field = document.activeElement;
  Object.getOwnPropertyDescriptor(Object.getPrototypeOf(field), 'value').set.call(field, text);
  field.dispatchEvent(new Event('input', {bubbles: true}));
};
"""
AUDIT = """(() => {
  const open = [...document.querySelectorAll('dialog[open]')].at(-1) ?? document;
  const small = [];
  for (const e of open.querySelectorAll('button, input:not([type=range]), select, summary, a')) {
    if (!e.checkVisibility() || e.disabled || e.closest('[inert]') || e.matches('.link')) continue;
    const target = e.closest('label') ?? e;
    const r = target.getBoundingClientRect(), x = r.x + r.width / 2, y = r.y + r.height / 2;
    if (y < 0 || y > innerHeight || x < 0 || x > innerWidth) continue;
    const inside = (dx, dy) => { const px = x + dx, py = y + dy;
      if (px < 1 || py < 1 || px > innerWidth - 1 || py > innerHeight - 1) return true;
      const at = document.elementFromPoint(px, py); return !at || target.contains(at) || at.closest('.request, .toast') && !target.closest('.request, .toast'); };
    if (!inside(0, 0)) continue;
    if ((r.width < 43.5 && !(inside(-21, 0) && inside(21, 0))) || (r.height < 43.5 && !(inside(0, -21) && inside(0, 21))))
      small.push((e.getAttribute('aria-label') || e.textContent).trim().slice(0, 24) + ' ' + Math.round(r.width) + 'x' + Math.round(r.height));
  }
  const cut = (e) => { for (let p = e.parentElement; p && p !== document.body; p = p.parentElement) if (getComputedStyle(p).overflowX !== 'visible' && p.getBoundingClientRect().right <= innerWidth + 1) return true; return false; };
  const wide = [...document.querySelectorAll('body *')].filter((e) => e.checkVisibility() && !e.closest('svg, .gdGhost, #gamepadLayer') && e.getBoundingClientRect().right > innerWidth + 1 && !cut(e)).slice(0, 3).map((e) => e.className || e.tagName);
  const scrolls = [...open.querySelectorAll('.pageBody, .sheetBody')].filter((e) => e.checkVisibility() && e.scrollHeight > e.clientHeight + 1).map((e) => e.scrollHeight - e.clientHeight);
  return {errors: __errors.splice(0), overflow: wide, small, scrolls};
})()"""


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--out", required=True)
    p.add_argument("--state", default=str(ROOT / "desktop/test/sample-state.json"))
    p.add_argument("--steps")
    p.add_argument("--sizes", default="1180x760,420x640")
    p.add_argument("--lang", default="en-US")
    p.add_argument("--picture", default=str(ROOT / "assets/ghostdesk-icon.png"))
    a = p.parse_args()
    page = ROOT / "desktop/dist/ui"
    if not (page / "index.html").is_file():
        raise FileNotFoundError("build the page first: (cd desktop && bun run build)")
    steps = json.loads(Path(a.steps).read_text()) if a.steps else [["start", ""]]
    fake = FAKE.replace("STATE", Path(a.state).read_text(), 1).replace("'PNG'", json.dumps(base64.b64encode(Path(a.picture).read_bytes()).decode()), 1)
    fake = f"Object.defineProperty(navigator,'languages',{{get:()=>[{json.dumps(a.lang)}]}});" + fake

    class Handler(http.server.SimpleHTTPRequestHandler):
        def log_message(self, *args): pass

        def end_headers(self):
            self.send_header("Content-Security-Policy", POLICY)
            super().end_headers()

    out = Path(a.out); out.mkdir(parents=True, exist_ok=True)
    result, proc = {}, None
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(Handler, directory=str(page)))
    server.daemon_threads = True
    threading.Thread(target=server.serve_forever, daemon=True).start()
    with tempfile.TemporaryDirectory(prefix="desktop-shots-", ignore_cleanup_errors=True) as td:
        try:
            proc, ws = launch_chrome(find_chrome(), Path(td))
            cdp = CDPClient(ws, timeout=15.0, handshake_timeout=15.0)
            for size in a.sizes.split(","):
                w, h = map(int, size.split("x"))
                _, sid = open_cdp_target(cdp)
                cdp.call("Emulation.setDeviceMetricsOverride", {"width": w, "height": h, "deviceScaleFactor": 1, "mobile": False}, session_id=sid)
                cdp.call("Emulation.setFocusEmulationEnabled", {"enabled": True}, session_id=sid)
                cdp.call("Page.addScriptToEvaluateOnNewDocument", {"source": fake}, session_id=sid)
                cdp.call("Page.navigate", {"url": f"http://127.0.0.1:{server.server_address[1]}/index.html"}, session_id=sid)
                time.sleep(1.2)
                for name, js in steps:
                    problem = cdp.evaluate("(async()=>{__calls.length=0;const wait=(ms)=>new Promise((r)=>setTimeout(r,ms));try{" + js + ";return ''}catch(e){return String(e.message)}})()", sid)
                    time.sleep(0.75)
                    png = cdp.call("Page.captureScreenshot", {"format": "png"}, session_id=sid)["data"]
                    (out / f"{name}-{size}.png").write_bytes(base64.b64decode(png))
                    found = cdp.evaluate(AUDIT, sid)
                    calls = cdp.evaluate("JSON.stringify(__calls.slice(0,8))", sid)
                    result[f"{name}-{size}"] = {k: v for k, v in {**found, "step": problem, "calls": json.loads(calls)}.items() if v}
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
