#!/usr/bin/env python3
"""
name: svg-vector
summary: Write the drawing of an SVG icon (groups, paths, linear and radial gradients in user space) as an Android vector group between the lines `<!-- logo -->` and `<!-- /logo -->` of a drawable.
params: --svg FILE (required), --into FILE (required), --place X,Y,SCALE (default 0,0,1)
effects: read, rewrites the part of --into between the two marks
example: python3 .blocks/svg-vector.py --svg web/icon.svg --into android/app/src/main/res/drawable/ic_launcher_foreground.xml --place 25.2,25.2,0.6
"""
import argparse, json, re, sys
import xml.etree.ElementTree as ET
from pathlib import Path

tag = lambda e: e.tag.split("}")[-1]


def argb(color, opacity=1.0):
    return f"#{round(float(opacity) * 255):02X}{color.lstrip('#').upper()}"


def gradient(g, pad):
    names = {"x1": "startX", "y1": "startY", "x2": "endX", "y2": "endY", "cx": "centerX", "cy": "centerY", "r": "gradientRadius"}
    if g.get("gradientUnits") != "userSpaceOnUse":
        raise ValueError(f"gradient {g.get('id')} is not in user space")
    kind = "linear" if tag(g) == "linearGradient" else "radial"
    at = "".join(f'\n{pad}        android:{names[k]}="{g.get(k)}"' for k in names if g.get(k))
    items = "".join(f'\n{pad}        <item android:offset="{s.get("offset")}" android:color="{argb(s.get("stop-color"), s.get("stop-opacity", 1))}" />' for s in g)
    return f'{pad}<aapt:attr name="android:fillColor">\n{pad}    <gradient\n{pad}        android:type="{kind}"{at}>{items}\n{pad}    </gradient>\n{pad}</aapt:attr>\n'


def draw(e, grads, pad):
    if tag(e) == "g":
        t = e.get("transform", "")
        m = re.fullmatch(r"(?:translate\((\S+) (\S+)\) scale\((\S+)\))?", t)
        if not m:
            raise ValueError(f"transform not supported: {t}")
        inner = "".join(draw(c, grads, pad + "    ") for c in e)
        return group(inner, *(m.groups() if t else (0, 0, 1)), pad)
    if tag(e) != "path":
        raise ValueError(f"element not supported: {tag(e)}")
    out, fill = [f'android:pathData="{e.get("d")}"'], e.get("fill")
    if fill.startswith("#"):
        out.append(f'android:fillColor="{argb(fill)}"')
    if e.get("stroke"):
        out += [f'android:strokeColor="{argb(e.get("stroke"))}"', f'android:strokeWidth="{e.get("stroke-width")}"']
        out += [f'android:{a}="{e.get(s)}"' for s, a in (("stroke-linecap", "strokeLineCap"), ("stroke-linejoin", "strokeLineJoin")) if e.get(s)]
    head = f"{pad}<path" + "".join(f"\n{pad}    {o}" for o in out)
    if fill.startswith("url(#"):
        return f"{head}>\n{gradient(grads[fill[5:-1]], pad + '    ')}{pad}</path>\n"
    return head + " />\n"


def group(inner, x, y, scale, pad):
    return f'{pad}<group\n{pad}    android:translateX="{x}"\n{pad}    android:translateY="{y}"\n{pad}    android:scaleX="{scale}"\n{pad}    android:scaleY="{scale}">\n{inner}{pad}</group>\n'


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--svg", required=True)
    p.add_argument("--into", required=True)
    p.add_argument("--place", default="0,0,1")
    a = p.parse_args()
    root, target = ET.parse(a.svg).getroot(), Path(a.into)
    grads = {g.get("id"): g for g in root.iter() if tag(g).endswith("Gradient")}
    inner = "".join(draw(c, grads, "        ") for c in root if tag(c) != "defs")
    text = target.read_text(encoding="utf-8")
    new, n = re.subn(r"(    <!-- logo -->\n).*?(    <!-- /logo -->)", lambda m: m[1] + group(inner, *a.place.split(","), "    ") + m[2], text, flags=re.S)
    if n != 1:
        raise ValueError("the target needs one pair of logo marks")
    target.write_text(new, encoding="utf-8")
    print(json.dumps({"file": a.into, "paths": inner.count("<path"), "changed": new != text}))


if __name__ == "__main__":
    try:
        main()
    except Exception as e:
        print(json.dumps({"error": f"{type(e).__name__}: {e}"}))
        sys.exit(1)
