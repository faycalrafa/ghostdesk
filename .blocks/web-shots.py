#!/usr/bin/env python3
"""
name: web-shots
summary: Render viewer screens in headless Chrome with mock data; save PNGs and report overflow and small touch targets.
params: --out DIR (required), --sizes WxH,... (default 320x640,412x915,844x390,1280x800), --states name,... (default all), --backdrop PNG (sample desktop shown as the stream)
effects: read, exec, writes PNGs to --out only
example: python3 .blocks/web-shots.py --out /tmp/shots --sizes 412x915 --states menu,control
"""
import argparse, base64, functools, http.server, json, sys, tempfile, threading, time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
from e2e.smoke.cdp import CDPClient
from e2e.smoke.web_harness import MOCK_STATUS, SmokeHTTPHandler, find_chrome, launch_chrome, open_cdp_target

DISPLAY = {"id": "d1", "name": "Built-in Screen", "width": 1920, "height": 1080, "pixelWidth": 1920,
           "pixelHeight": 1080, "refreshRate": 60, "scale": 1, "primary": True, "virtual": False}
STATUS = {**MOCK_STATUS, "name": "neon-desk", "platform": "linux", "displays": [DISPLAY], "version": (ROOT / "VERSION").read_text().strip(),
          "codecs": ["H265", "H264"], "encoderBackend": "vaapi", "sessionMode": "open_physical", "screenPower": "on",
          "encoderVendor": "Mesa Gallium driver 25.3.6-0+24.04+noble for AMD Radeon Graphics (radeonsi, renoir)",
          "direct": {"enabled": True, "port": 7442, "token": "ABC123"}, "gamepad": {"available": True, "reason": ""}}
BASE = """for (const d of document.querySelectorAll('dialog[open]')) d.close();
document.getElementById('dockMoreMenu').hidden = true;
const conn = document.getElementById('connection'); window.__shotConn = CONN; conn.hidden = !CONN;
if (!window.__shotObs) (window.__shotObs = new MutationObserver(() => { if (conn.hidden === window.__shotConn) conn.hidden = !window.__shotConn; })).observe(conn, { attributeFilter: ['hidden'] });
document.getElementById('gamepadMenu').hidden = true; document.getElementById('connection').style.display = CONN ? '' : 'none';
document.getElementById('viewer').classList.remove('hud-on'); document.getElementById('statsHud').hidden = true;
document.getElementById('toolbar').classList.remove('collapsed'); document.getElementById('revealBar').classList.remove('visible');"""
CLICK = "document.getElementById('%s')?.click();"
PAD = "window.__ghostdeskController({connected:%s});"
STATES = {
    "connection": (True, ""), "dock": (False, ""), "menu": (False, CLICK % "dockMoreButton"),
    "display": (False, CLICK % "displayButton"),
    "control": (False, CLICK % "controlCenterButton"), "clipboard": (False, CLICK % "clipboardButton"),
    "hud": (False, "document.getElementById('viewer').classList.add('hud-on');document.getElementById('statsHud').hidden=false;document.getElementById('statsHudText').textContent='30 fps · video 62 ms · sound 118 ms · 6.8 Mbps';"),
    "hud-collapsed": (False, "document.getElementById('viewer').classList.add('hud-on');document.getElementById('statsHud').hidden=false;document.getElementById('toolbar').classList.add('collapsed');document.getElementById('revealBar').classList.add('visible');"),
    "keybar": (False, CLICK % "dockKeyboard"),
    "gamepad-menu": (False, CLICK % "gamepadButton"),
    "gamepad": (False, CLICK % "gamepadButton" + "document.querySelector('#gamepadMenu [data-preset=xbox]')?.click();"),
    "gamepad-playstation": (False, CLICK % "gamepadButton" + "document.querySelector('#gamepadMenu [data-preset=playstation]')?.click();"),
    "gamepad-generic": (False, CLICK % "gamepadButton" + "document.querySelector('#gamepadMenu [data-preset=generic]')?.click();"),
    "gamepad-physical": (False, PAD % "false" + PAD % "true,buttons:1"),
    "gamepad-physical-menu": (False, PAD % "false" + PAD % "true,buttons:1" + CLICK % "gamepadButton"),
    "gamepad-physical-lost": (False, PAD % "false" + PAD % "true,buttons:1" + PAD % "false"),
    "gamepad-edit": (False, CLICK % "gamepadButton" + "document.querySelector('#gamepadMenu [data-action=edit]')?.click();"),
}
AUDIT = """(() => { const small=[], over=[]; const vis=e=>e.checkVisibility?.({opacityProperty:true,visibilityProperty:true});
const name=e=>e.id||e.getAttribute('aria-label')||e.textContent.trim().slice(0,24);
const modal=document.querySelector('dialog[open]');
for (const e of (modal||document).querySelectorAll('button,select,input,summary')) { if(!vis(e)) continue; const r=e.getBoundingClientRect();
 if(!r.width||r.bottom<0||r.top>innerHeight) continue; if(r.height<43.5||r.width<43.5) small.push(name(e)+' '+Math.round(r.width)+'x'+Math.round(r.height)); }
for (const e of document.querySelectorAll('dialog[open],dialog[open] *,#toolbar,#toolbar *,#gamepadLayer *,.connectionCard,.connectionCard *,#dockMoreMenu *,#statsHud')) { if(!vis(e)) continue;
 const r=e.getBoundingClientRect(); if(r.width&&(r.right>innerWidth+1||r.left<-1||e.scrollWidth>e.clientWidth+1&&getComputedStyle(e).overflowX!=='visible')) over.push(name(e)); }
return {small:small.length,smallSample:small.slice(0,8),overflow:over.length,overflowSample:over.slice(0,5)} })()"""


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--out", required=True)
    p.add_argument("--sizes", default="320x640,412x915,844x390,1280x800")
    p.add_argument("--states", default=",".join(STATES))
    p.add_argument("--backdrop")
    a = p.parse_args()
    backdrop = ""
    if a.backdrop:
        uri = "data:image/png;base64," + base64.b64encode(Path(a.backdrop).read_bytes()).decode()
        backdrop = "document.getElementById('viewer').style.background='#09090b center/contain no-repeat url(" + uri + ")';document.getElementById('stage').style.background='transparent';document.querySelector('#stage video,video').style.visibility='hidden';"
    out = Path(a.out); out.mkdir(parents=True, exist_ok=True)
    result, proc, server = {}, None, None
    with tempfile.TemporaryDirectory(prefix="web-shots-", ignore_cleanup_errors=True) as td:
        try:
            handler = type("H", (SmokeHTTPHandler,), {"status_state": STATUS})
            server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), functools.partial(handler, directory=str(ROOT / "web")))
            threading.Thread(target=server.serve_forever, daemon=True).start()
            proc, ws = launch_chrome(find_chrome(), Path(td))
            cdp = CDPClient(ws, timeout=15.0, handshake_timeout=15.0)
            for size in a.sizes.split(","):
                w, h = map(int, size.split("x")); touch = w < 1000
                _, sid = open_cdp_target(cdp)
                cdp.call("Emulation.setDeviceMetricsOverride", {"width": w, "height": h, "deviceScaleFactor": 2 if touch else 1, "mobile": touch}, session_id=sid)
                cdp.call("Emulation.setTouchEmulationEnabled", {"enabled": touch, "maxTouchPoints": 5 if touch else 1}, session_id=sid)
                cdp.call("Page.addScriptToEvaluateOnNewDocument", {"source": "window.GhostDeskAndroid={gamepadSupported:()=>true};"}, session_id=sid)
                cdp.call("Page.navigate", {"url": f"http://127.0.0.1:{server.server_address[1]}/"}, session_id=sid)
                time.sleep(1.5)
                for state in a.states.split(","):
                    conn, js = STATES[state]
                    cdp.evaluate("(()=>{" + BASE.replace("CONN", str(conn).lower()) + backdrop + js + "return true})()", sid)
                    time.sleep(0.45)
                    png = cdp.call("Page.captureScreenshot", {"format": "png"}, session_id=sid)["data"]
                    (out / f"{state}-{size}.png").write_bytes(base64.b64decode(png))
                    r = cdp.evaluate(AUDIT, sid)
                    result[f"{state}-{size}"] = r if touch else {k: v for k, v in r.items() if "small" not in k}
            cdp.close()
        finally:
            if proc: proc.terminate(); proc.wait(timeout=5)
            if server: server.shutdown()
    print(json.dumps({"out": str(out), "shots": len(result), "audit": result}, ensure_ascii=False))


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(json.dumps({"error": f"{type(e).__name__}: {e}"})); sys.exit(1)
