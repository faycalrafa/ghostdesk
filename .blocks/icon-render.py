#!/usr/bin/env python3
"""
name: icon-render
summary: Render an SVG icon to square transparent PNGs with headless Chrome. At 32 px and below, the element whose id ends in `-halo` is removed and the one ending in `-art` is scaled by --small-scale round the centre of the viewBox.
params: --svg FILE (required), --out DIR (required), --sizes N,... (default 512,180,32), --small-scale N (default 1; use more only when the drawing leaves room round it)
effects: read, exec, writes <name>-<size>.png to --out only
example: python3 .blocks/icon-render.py --svg web/icon.svg --out dist/icons --sizes 512,180,32
"""
import argparse, base64, json, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tests"))
from e2e.smoke.cdp import CDPClient
from e2e.smoke.web_harness import find_chrome, launch_chrome, open_cdp_target

DRAW = """(() => {
  const size = %d, svg = new DOMParser().parseFromString(%s, 'image/svg+xml').documentElement;
  if (svg.localName !== 'svg') throw new Error('not an SVG file');
  svg.setAttribute('width', size); svg.setAttribute('height', size);
  document.documentElement.style.background = 'transparent';
  document.body.style.margin = '0';
  document.body.replaceChildren(document.adoptNode(svg));
  svg.style.display = 'block';
  if (size <= 32) {
    svg.querySelector('[id$="-halo"]')?.remove();
    const art = svg.querySelector('[id$="-art"]'), box = svg.viewBox.baseVal;
    const x = box.x + box.width / 2, y = box.y + box.height / 2;
    art?.setAttribute('transform', `translate(${x} ${y}) scale(%s) translate(${-x} ${-y})`);
  }
  return size;
})()"""


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--svg", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--sizes", default="512,180,32")
    p.add_argument("--small-scale", type=float, default=1.0)
    a = p.parse_args()
    source = Path(a.svg)
    text = source.read_text(encoding="utf-8")
    out = Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    files, proc = [], None
    with tempfile.TemporaryDirectory(prefix="icon-render-", ignore_cleanup_errors=True) as td:
        try:
            proc, ws = launch_chrome(find_chrome(), Path(td))
            cdp = CDPClient(ws, timeout=15.0, handshake_timeout=15.0)
            _, sid = open_cdp_target(cdp)
            cdp.call("Emulation.setDefaultBackgroundColorOverride", {"color": {"r": 0, "g": 0, "b": 0, "a": 0}}, session_id=sid)
            for size in [int(s) for s in a.sizes.split(",")]:
                cdp.call("Emulation.setDeviceMetricsOverride", {"width": size, "height": size, "deviceScaleFactor": 1, "mobile": False}, session_id=sid)
                cdp.evaluate(DRAW % (size, json.dumps(text), a.small_scale), sid)
                clip = {"x": 0, "y": 0, "width": size, "height": size, "scale": 1}
                png = cdp.call("Page.captureScreenshot", {"format": "png", "clip": clip}, session_id=sid)["data"]
                target = out / f"{source.stem}-{size}.png"
                target.write_bytes(base64.b64decode(png))
                files.append(str(target))
            cdp.close()
        finally:
            if proc:
                proc.terminate()
                proc.wait(timeout=5)
    print(json.dumps({"files": files}))


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(json.dumps({"error": f"{type(e).__name__}: {e}"}))
        sys.exit(1)
