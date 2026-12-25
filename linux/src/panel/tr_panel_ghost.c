#include "tr_panel_ghost.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RGB(hex) (((hex) >> 16) & 0xFF) / 255.0, (((hex) >> 8) & 0xFF) / 255.0, ((hex) & 0xFF) / 255.0
#define DEG(d) ((d) * M_PI / 180.0)

static bool g_animated;

void tr_panel_ghost_set_animated(bool on) { g_animated = on; }

double tr_panel_ghost_time(int64_t now_ms) { return g_animated ? (double)now_ms / 1000.0 : 0.0; }

bool tr_panel_ghost_update_mood(const tr_panel_state_t *st, tr_panel_ghost_mood_t *mood) {
    if (!st || !st->update_sheet_open) return false;
    if (strcmp(st->update_state, "ready") == 0) {
        *mood = TR_PANEL_GHOST_HAPPY;
        return true;
    }
    *mood = TR_PANEL_GHOST_WORKING;
    return strcmp(st->update_state, "downloading") == 0 || strcmp(st->update_state, "verifying") == 0 ||
           strcmp(st->update_state, "installing") == 0;
}

static void ellipse(const tr_gfx_t *g, cairo_t *cr, double x, double y, double rx, double ry) {
    g->save(cr);
    g->translate(cr, x, y);
    g->scale(cr, rx, ry);
    g->new_sub_path(cr);
    g->arc(cr, 0.0, 0.0, 1.0, 0.0, 2.0 * M_PI);
    g->restore(cr);
}

static void body_path(const tr_gfx_t *g, cairo_t *cr, double t, double amp) {
#define Y(x, base) ((base) + sin(4.2 * t + 0.2 * (x)) * amp)
    g->new_path(cr);
    g->move_to(cr, 32, 5);
    g->curve_to(cr, 18.75, 5, 8, 15.75, 8, 29);
    g->line_to(cr, 8, Y(8, 54.2));
    g->curve_to(cr, 8, Y(8, 57.05), 11.12, Y(11, 58.8), 13.55, Y(13.5, 57.32));
    g->line_to(cr, 19.1, Y(19, 53.92));
    g->curve_to(cr, 20.88, Y(21, 52.83), 23.12, Y(23, 52.83), 24.9, Y(25, 53.92));
    g->line_to(cr, 29.1, Y(29, 56.5));
    g->curve_to(cr, 30.88, Y(31, 57.59), 33.12, Y(33, 57.59), 34.9, Y(35, 56.5));
    g->line_to(cr, 39.1, Y(39, 53.92));
    g->curve_to(cr, 40.88, Y(41, 52.83), 43.12, Y(43, 52.83), 44.9, Y(45, 53.92));
    g->line_to(cr, 50.45, Y(50.5, 57.32));
    g->curve_to(cr, 52.88, Y(53, 58.8), 56, Y(56, 57.05), 56, Y(56, 54.2));
    g->line_to(cr, 56, 29);
    g->curve_to(cr, 56, 15.75, 45.25, 5, 32, 5);
    g->close_path(cr);
#undef Y
}

static void draw_arm(const tr_gfx_t *g, cairo_t *cr, double pivot, double dir, double deg,
                     double r, double gr, double b, double alpha) {
    g->save(cr);
    g->translate(cr, pivot, 36.0);
    g->rotate(cr, DEG(deg));
    g->new_path(cr);
    ellipse(g, cr, dir * 5.0, 0.0, 5.0, 3.6);
    g->set_source_rgba(cr, r, gr, b, alpha);
    g->fill(cr);
    g->restore(cr);
}

static void draw_body(const tr_gfx_t *g, cairo_t *cr, double t, double amp, double alpha) {
    g->save(cr);
    body_path(g, cr, t, amp);
    g->clip(cr);
    cairo_pattern_t *main_pat = g->pattern_create_linear(8, 6, 54, 58);
    g->pattern_add_color_stop_rgba(main_pat, 0.0, RGB(0x38BDF8), alpha);
    g->pattern_add_color_stop_rgba(main_pat, 0.55, RGB(0x0284C7), alpha);
    g->pattern_add_color_stop_rgba(main_pat, 1.0, RGB(0x1D4ED8), alpha);
    g->set_source(cr, main_pat);
    g->rectangle(cr, 0, 0, 64, 64);
    g->fill(cr);
    g->pattern_destroy(main_pat);

    cairo_pattern_t *facet = g->pattern_create_linear(20, 6, 56, 48);
    g->pattern_add_color_stop_rgba(facet, 0.0, RGB(0x7DD3FC), 0.58 * alpha);
    g->pattern_add_color_stop_rgba(facet, 1.0, RGB(0x2563EB), 0.58 * alpha);
    g->set_source(cr, facet);
    g->move_to(cr, 12, 0);
    g->line_to(cr, 64, 0);
    g->line_to(cr, 64, 52);
    g->close_path(cr);
    g->fill(cr);
    g->pattern_destroy(facet);

    g->set_source_rgba(cr, RGB(0x1E3A8A), 0.34 * alpha);
    g->move_to(cr, 0, 34);
    g->line_to(cr, 40, 64);
    g->line_to(cr, 0, 64);
    g->close_path(cr);
    g->fill(cr);
    g->restore(cr);
}

static void draw_face(const tr_gfx_t *g, cairo_t *cr, tr_panel_ghost_mood_t mood, double t) {
    g->set_line_cap(cr, TR_CAIRO_LINE_CAP_ROUND);
    g->set_line_join(cr, TR_CAIRO_LINE_JOIN_ROUND);
    g->new_path(cr);

    if (mood == TR_PANEL_GHOST_HAPPY) {
        g->set_source_rgba(cr, RGB(0x0F1626), 1.0);
        g->set_line_width(cr, 3.0);
        g->move_to(cr, 17.5, 33);
        g->curve_to(cr, 19, 28, 26, 28, 27.5, 33);
        g->move_to(cr, 36.5, 33);
        g->curve_to(cr, 38, 28, 45, 28, 46.5, 33);
        g->stroke(cr);
        g->set_source_rgba(cr, RGB(0xF9A8D4), 1.0);
        ellipse(g, cr, 16, 41, 3.6, 2.0);
        ellipse(g, cr, 48, 41, 3.6, 2.0);
        g->fill(cr);
    } else if (mood == TR_PANEL_GHOST_OFFLINE) {
        /* half-closed: the lower part of the open eye under a flat lid */
        g->set_source_rgba(cr, RGB(0x0F1626), 1.0);
        for (int i = 0; i < 2; ++i) {
            double x = i ? 36.0 : 17.0;
            g->move_to(cr, x, 31);
            g->line_to(cr, x, 33);
            g->arc_negative(cr, x + 5.5, 33, 5.5, M_PI, M_PI / 2.0);
            g->arc_negative(cr, x + 5.5, 33, 5.5, M_PI / 2.0, 0.0);
            g->line_to(cr, x + 11, 31);
            g->close_path(cr);
        }
        g->fill(cr);
        g->set_source_rgba(cr, 1.0, 1.0, 1.0, 1.0);
        ellipse(g, cr, 22.5, 34, 1.8, 1.8);
        ellipse(g, cr, 41.5, 34, 1.8, 1.8);
        g->fill(cr);
    } else {
        double k = fmod(t, 4.6) / 4.6;
        double open = (t > 0.0 && k > 0.94) ? 1.0 - 0.92 * sin(M_PI * (k - 0.94) / 0.06) : 1.0;
        double gaze = (mood == TR_PANEL_GHOST_SEARCHING) ? 3.0 * sin(2.0 * M_PI * t / 1.6) : 0.0;
        g->save(cr);
        g->translate(cr, 0, 31);
        g->scale(cr, 1.0, open);
        g->translate(cr, 0, -31);
        g->set_source_rgba(cr, RGB(0x0F1626), 1.0);
        for (int i = 0; i < 2; ++i) {
            double x = i ? 36.0 : 17.0;
            g->new_sub_path(cr);
            g->arc(cr, x + 5.5, 29.0, 5.5, M_PI, 2.0 * M_PI);
            g->arc(cr, x + 5.5, 33.0, 5.5, 0.0, M_PI);
            g->close_path(cr);
        }
        g->fill(cr);
        g->set_source_rgba(cr, 1.0, 1.0, 1.0, 1.0);
        ellipse(g, cr, 22.5 + gaze, 31, 2.3, 2.3);
        ellipse(g, cr, 41.5 + gaze, 31, 2.3, 2.3);
        g->fill(cr);
        g->restore(cr);
    }

    g->set_source_rgba(cr, RGB(0x0F1626), 1.0);
    g->set_line_width(cr, 2.0);
    if (mood == TR_PANEL_GHOST_OFFLINE) {
        g->move_to(cr, 30, 43);
        g->line_to(cr, 34, 43);
    } else {
        g->move_to(cr, 29.5, 41.5);
        g->curve_to(cr, 30.5, 43.6, 33.5, 43.6, 34.5, 41.5);
    }
    g->stroke(cr);
}

/* Parts that stay still behind the moving group */
static void draw_backdrop(const tr_gfx_t *g, cairo_t *cr, tr_panel_ghost_mood_t mood, double t) {
    g->set_line_cap(cr, TR_CAIRO_LINE_CAP_ROUND);
    g->new_path(cr);
    if (mood == TR_PANEL_GHOST_WORKING) {
        double done = t > 0.0 ? fmod(t, 2.4) / 2.4 : 0.65;
        g->set_line_width(cr, 2.8);
        g->set_source_rgba(cr, RGB(0x38BDF8), 0.16);
        g->arc(cr, 32, 32, 36, 0.0, 2.0 * M_PI);
        g->stroke(cr);
        g->set_source_rgba(cr, RGB(0x38BDF8), 1.0);
        g->arc(cr, 32, 32, 36, -M_PI / 2.0, -M_PI / 2.0 + done * 2.0 * M_PI);
        g->stroke(cr);
    } else if (mood == TR_PANEL_GHOST_SEARCHING) {
        int lit = (int)(fmod(t, 1.2) / 0.4);
        g->set_line_width(cr, 2.0);
        for (int i = 0; i < 3; ++i) {
            g->set_source_rgba(cr, RGB(0x38BDF8), (t <= 0.0 || lit == i) ? 1.0 : 0.3);
            g->new_path(cr);
            g->arc(cr, 32, 2, 5.0 + 4.0 * i, 1.25 * M_PI, 1.75 * M_PI);
            g->stroke(cr);
        }
    }
}

void tr_panel_draw_ghost(const tr_gfx_t *g, cairo_t *cr, tr_panel_ghost_mood_t mood,
                         double cx, double cy, double size, double t) {
    if (!g->curve_to || !g->arc_negative || !g->rotate || size <= 0.0) return;

    bool happy = (mood == TR_PANEL_GHOST_HAPPY);
    double amp = (mood == TR_PANEL_GHOST_OFFLINE) ? 0.5 : 1.5;
    double alpha = (mood == TR_PANEL_GHOST_OFFLINE) ? 0.55 : 1.0;

    g->save(cr);
    g->translate(cr, cx - size * 0.5, cy - size * 0.5);
    g->scale(cr, size / 64.0, size / 64.0);
    draw_backdrop(g, cr, mood, t);

    double arm = 0.0;
    if (happy) {
        double sway = sin(2.0 * M_PI * t / 0.5);
        g->translate(cr, 32, 38.4 - 4.0 * fabs(sway));
        g->rotate(cr, DEG(5.0 * sway));
        g->translate(cr, -32, -38.4);
        arm = 41.0 - 21.0 * cos(2.0 * M_PI * t / 0.72);
    }
    draw_arm(g, cr, 11.5, -1.0, arm, RGB(0x1E8FD0), alpha);
    draw_arm(g, cr, 52.5, 1.0, -arm, RGB(0x2563EB), alpha);
    draw_body(g, cr, t, amp, alpha);
    draw_face(g, cr, mood, t);
    g->restore(cr);
}
