#!/usr/bin/env python3
"""
name: i18n-add
summary: Add viewer strings to web/i18n.js (English) and the eight packs from one JSON file, then set I18N_VERSION. Strings desk.* go to the desktop app's own files.
params: --data FILE ({"key": {"en","zh-Hans","zh-Hant","ja","ko","de","fr","es","pt"}}), --after KEY (new keys follow it)
effects: writes web/i18n.js, web/i18n/*.json and web/i18n/hub/*.json (hub.* keys), or desktop/src/ui/words/*.json (desk.* keys); a key that exists gets the new text
example: python3 .blocks/i18n-add.py --data strings.json --after hub.chat.unread
"""
import argparse, json, re, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "scripts"))
sys.dont_write_bytecode = True


def quoted(value):
    return json.dumps(value, ensure_ascii=False)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--data", required=True)
    ap.add_argument("--after", required=True)
    a = ap.parse_args()
    from importlib import util
    spec = util.spec_from_file_location("minify_web", ROOT / "scripts" / "minify-web.py")
    minify = util.module_from_spec(spec)
    spec.loader.exec_module(minify)
    data = json.loads(Path(a.data).read_text(encoding="utf-8"))
    locales = minify.EXTERNAL_I18N_LOCALES
    for key, texts in data.items():
        missing = [l for l in ("en", *locales) if not texts.get(l)]
        if missing:
            raise ValueError(f"{key} lacks {', '.join(missing)}")

    def placed(keys, new):
        rest = [k for k in keys if k not in new]
        at = rest.index(a.after) + 1 if a.after in rest else len(rest)  # the other file's key
        return rest[:at] + list(new) + rest[at:]

    desk = [k for k in data if k.startswith("desk.")]
    if desk:
        if len(desk) < len(data):
            raise ValueError("desk.* keys need a file of their own")
        for lang in ("en", *locales):
            base = ROOT / "desktop" / "src" / "ui" / "words" / f"{lang}.json"
            extra = ROOT / "desktop" / "src" / "ui" / "words" / "extra" / f"{lang}.json"
            pack = json.loads(base.read_text(encoding="utf-8"))
            epack = json.loads(extra.read_text(encoding="utf-8")) if extra.exists() else {}
            for k in desk:
                if k in epack or (k not in pack and len(pack) >= 478):
                    epack[k] = data[k][lang]
                else:
                    pack[k] = data[k][lang]
            order = placed([k for k in pack if k not in desk] + [k for k in desk if k in pack], [k for k in desk if k in pack])
            base_out = json.dumps({k: pack[k] for k in order}, ensure_ascii=False, indent=2)
            base.write_text(base_out.replace("\u00a0", "\\u00a0") + "\n", encoding="utf-8")
            if epack:
                extra.parent.mkdir(exist_ok=True)
                extra_out = json.dumps(epack, ensure_ascii=False, indent=2)
                extra.write_text(extra_out.replace("\u00a0", "\\u00a0") + "\n", encoding="utf-8")
        print(json.dumps({"keys": len(data)}))
        return

    js = ROOT / "web" / "i18n.js"
    lines = js.read_text(encoding="utf-8").split("\n")
    lines = [l for l in lines if not any(l.lstrip().startswith((f'"{k}":', f"'{k}':")) for k in data)]
    at = next(i for i, l in enumerate(lines) if l.lstrip().startswith((f'"{a.after}":', f"'{a.after}':")))
    lines[at + 1:at + 1] = [f"  {quoted(k)}: {quoted(v['en'])}," for k, v in data.items()]
    js.write_text("\n".join(lines), encoding="utf-8")
    for lang in locales:
        for folder, hub in (("", False), ("hub", True)):  # hub.* strings have their own files
            new = [k for k in data if k.startswith("hub.") == hub]
            if not new:
                continue
            path = ROOT / "web" / "i18n" / folder / f"{lang}.json"
            pack = json.loads(path.read_text(encoding="utf-8"))
            order = placed(list(pack), new)
            pack.update({k: data[k][lang] for k in new})
            out = json.dumps({k: pack[k] for k in order}, ensure_ascii=False, indent=2)
            path.write_text(out.replace("\u00a0", "\\u00a0") + "\n", encoding="utf-8")  # kept visible
    version, _ = minify._compute_i18n_packs(str(ROOT / "web" / "i18n"))
    text = js.read_text(encoding="utf-8")
    js.write_text(re.sub(r"(export const I18N_VERSION = ')[0-9a-f]+'", rf"\g<1>{version}'", text), encoding="utf-8")
    print(json.dumps({"keys": len(data), "version": version}))


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, StopIteration, KeyError) as exc:
        print(json.dumps({"error": str(exc) or "key to follow not found"}))
        sys.exit(1)
