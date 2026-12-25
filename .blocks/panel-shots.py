#!/usr/bin/env python3
"""
name: panel-shots
summary: Render the Linux panel (device list, setup, settings, change) from its preview data to PNGs, or fuzz it, without a window.
params: --build DIR (a built linux tree with the Hub UI), --out DIR, --widths N,... (default 420,700), --height N (default 680), --fuzz N (steps of seeded input instead of pictures, in its own network and home)
effects: read, exec, writes PNGs to --out only; no window, no host, no settings
example: python3 .blocks/panel-shots.py --build linux/build-full --out /tmp/panel
"""
import argparse, json, os, shlex, subprocess, sys, tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HARNESS = r"""
#include "panel/tr_panel_account.h"
#include "panel/tr_panel_nearby.h"
#include "panel/tr_panel_rows.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The panel's own fuzz step, random clicks, and the states that only a host would bring */
static int fuzz(const tr_gfx_t *g, const tr_palette_t *pal, int steps, int seed) {
    static tr_wl_panel_t p;
    uint64_t rng = (uint64_t)seed * 0x2545F4914F6CDD1DULL + 1;
    p.gfx = *g;
    p.pal = *pal;
    p.cfg.fuzz_steps = steps;
    p.cfg.host_port = 1;
    p.keymap_fd = p.wake_evfd = p.inotify_fd = -1;
    p.scale = 1;
    p.width = TR_PANEL_DEFAULT_W;
    p.height = TR_PANEL_MAX_H;
    p.running = p.configured = true;
    tr_panel_populate_preview_state(&p.state);
    tr_panel_relayout(&p);
    cairo_surface_t *s = p.gfx.image_surface_create(TR_CAIRO_FORMAT_ARGB32, TR_PANEL_MAX_W, TR_PANEL_MAX_H);
    for (int i = 0; i < steps; ++i) {
        rng ^= rng << 13, rng ^= rng >> 7, rng ^= rng << 17;
        p.state.nearby_moved_ms = p.state.acct.moved_ms = 0;
        if (rng % 97 == 0) tr_panel_populate_preview_state(&p.state);
        if (rng % 89 == 0) {
            p.state.acct.sheet = (tr_panel_sheet_t)((rng >> 8) % 3);
            p.state.acct.can_type = (rng >> 12) & 1;
            tr_panel_relayout(&p);
        }
        if (rng % 3 == 0) tr_panel_fuzz_step(&p, &rng);
        if (rng % 3 == 1) {
            tr_panel_inject_pointer_motion(&p, (double)((rng >> 16) % (uint64_t)p.width),
                                           (double)((rng >> 40) % (uint64_t)p.height));
            tr_panel_inject_pointer_button(&p, true);
            tr_panel_inject_pointer_button(&p, false);
        }
        if (rng % 3 == 2) tr_panel_inject_keyboard_key(&p, (uint32_t)((rng >> 24) % 64));
        p.running = true;
        cairo_t *cr = p.gfx.create(s);
        tr_panel_render(&p.gfx, cr, 1.0, 1.0, &p.layout, &p.pal, &p.state, p.scroll_y, p.hovered, p.pressed,
                        tr_panel_monotonic_ms());
        p.gfx.destroy(cr);
    }
    p.gfx.surface_destroy(s);
    tr_panel_account_end(&p);
    tr_panel_cleanup_pending_clips(&p);
    tr_panel_cleanup_refresh(&p);
    tr_panel_cleanup_autostart(&p);
    tr_panel_cleanup_update(&p);
    tr_panel_cleanup_wake(&p);
    printf("fuzzed %d\n", steps);
    return 0;
}

int main(int argc, char **argv) {
    static const char *const scenes[] = {"list", "list-end", "setup", "settings", "change"};
    static tr_panel_state_t st;
    tr_gfx_t g;
    tr_palette_t pal;
    tr_omarchy_theme_t theme = {0};
    if (argc < 4 || !tr_panel_gfx_load(&g)) return 1;
    tr_panel_build_palette(&theme, &pal);
    if (strcmp(argv[1], "--fuzz") == 0) return fuzz(&g, &pal, atoi(argv[2]), atoi(argv[3]));
    for (int a = 3; a < argc; ++a) {
        int w = atoi(argv[a]), h = atoi(argv[2]);
        for (int i = 0; i < 5; ++i) {
            tr_layout_t l;
            tr_hit_t none = {TR_HIT_NONE, -1};
            char path[4096];
            tr_panel_populate_preview_state(&st);
            if (i == 2 || i == 4) {
                st.acct.sheet = TR_PANEL_SHEET_SETUP;
                st.acct.can_type = true;
                st.acct.changing = i == 4;
                st.acct.field = 1;
                st.acct.typed = 10;
                snprintf(st.acct.user, sizeof(st.acct.user), "faycal");
            }
            if (i == 3) {
                st.acct.sheet = TR_PANEL_SHEET_SETTINGS;
                st.nearby_paired_count = 2;
                snprintf(st.nearby_paired[0].id, sizeof(st.nearby_paired[0].id), "a");
                snprintf(st.nearby_paired[1].id, sizeof(st.nearby_paired[1].id), "b");
                snprintf(st.nearby_paired[0].name, sizeof(st.nearby_paired[0].name), "Pixel 5");
                snprintf(st.nearby_paired[0].code, sizeof(st.nearby_paired[0].code), "5C08-E2F1-6B7A-90D4");
                snprintf(st.nearby_paired[1].name, sizeof(st.nearby_paired[1].name), "Studio desktop");
                snprintf(st.nearby_paired[1].code, sizeof(st.nearby_paired[1].code), "B41D-77E0-9A52-C3F8");
            }
            tr_panel_compute_layout(w, h, &st, &l);
            cairo_surface_t *s = g.image_surface_create(TR_CAIRO_FORMAT_ARGB32, w * 2, h * 2);
            cairo_t *cr = g.create(s);
            double scroll = i == 1 ? tr_panel_max_peers_scroll(&l, &st) : 0.0;
            tr_panel_render(&g, cr, 2.0, 2.0, &l, &pal, &st, scroll, none, none, tr_panel_monotonic_ms());
            g.surface_flush(s);
            snprintf(path, sizeof(path), "%s/%s-%d.png", argv[1], scenes[i], w);
            if (g.surface_write_to_png(s, path) != TR_CAIRO_STATUS_SUCCESS) return 1;
            g.destroy(cr);
            g.surface_destroy(s);
        }
    }
    return 0;
}
"""


def run(cmd, cwd=None, env=None):
    done = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, text=True, timeout=600)
    if done.returncode:
        raise RuntimeError((done.stderr or done.stdout).strip()[-1500:])
    return done.stdout


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--build", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--widths", default="420,700")
    ap.add_argument("--height", type=int, default=680)
    ap.add_argument("--fuzz", type=int, default=0)
    args = ap.parse_args()
    build, out = Path(args.build).resolve(), Path(args.out).resolve()
    out.mkdir(parents=True, exist_ok=True)
    link = run(["ninja", "-C", str(build), "-t", "commands", "ghostdesk"]).strip().splitlines()[-1]
    words = shlex.split(link.removeprefix(": && ").removesuffix(" && :"))
    with tempfile.TemporaryDirectory() as tmp:
        src, obj, binary = Path(tmp, "shots.c"), Path(tmp, "shots.o"), Path(tmp, "shots")
        src.write_text(HARNESS)
        run([words[0], *[w for w in words if w.startswith("-fsanitize")], "-std=gnu11", "-D_GNU_SOURCE", f"-I{ROOT}/linux/src", f"-I{ROOT}/linux/include",
             f"-I{ROOT}/shared", "-c", str(src), "-o", str(obj)])
        words = [str(obj) if w.endswith("src/main.c.o") else w for w in words]
        words[words.index("-o") + 1] = str(binary)
        run(words, cwd=build)
        if args.fuzz:
            env = {"HOME": tmp, "XDG_CONFIG_HOME": tmp, "XDG_RUNTIME_DIR": tmp, "PATH": tmp,
                   **{k: v for k, v in os.environ.items() if k in ("ASAN_OPTIONS", "UBSAN_OPTIONS")}}
            for seed in (1, 2, 3):
                run(["/usr/bin/unshare", "-rn", str(binary), "--fuzz", str(args.fuzz), str(seed)], env=env)
            print(json.dumps({"ok": True, "fuzzed": 3 * args.fuzz}))
            return
        widths = args.widths.split(",")
        run([str(binary), str(out), str(args.height), *widths])
    print(json.dumps({"ok": True, "out": str(out), "pictures": len(list(out.glob("*.png")))}))


if __name__ == "__main__":
    try:
        main()
    except Exception as exc:
        print(json.dumps({"error": str(exc)}))
        sys.exit(1)
