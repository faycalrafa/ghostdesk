#include "tr_panel_nearby.h"
#include "nearby/tr_nearby_text.h"

#include <stdio.h>
#include <string.h>

#define TEXT_X 60.0 /* as in the other rows */
#define PAD ((double)TR_CARD_PAD - 1.0)

static const tr_text_style_t k_name = {"Inter, Sans", 13.5, TR_PANGO_WEIGHT_SEMIBOLD,
                                       TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END};
static const tr_text_style_t k_sub = {"Inter, Sans", 11.5, TR_PANGO_WEIGHT_NORMAL,
                                      TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END};
static const tr_text_style_t k_heading = {"Inter, Sans", 12.0, TR_PANGO_WEIGHT_SEMIBOLD,
                                          TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END};
static const tr_text_style_t k_file = {"Inter, Sans", 11.5, TR_PANGO_WEIGHT_NORMAL,
                                       TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_MIDDLE};
static const tr_text_style_t k_button = {"Inter, Sans", 11.5, TR_PANGO_WEIGHT_SEMIBOLD,
                                         TR_PANGO_ALIGN_CENTER, TR_PANGO_ELLIPSIZE_END};

/* ---- geometry ---- */

static bool inside(tr_rect_t r, double x, double y) {
    return x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h;
}

void tr_panel_nearby_buttons(const tr_rect_t *row, tr_rect_t *refuse, tr_rect_t *accept,
                             tr_rect_t *cancel) {
    double right = row->x + row->w - PAD, w = 64.0, h = (double)TR_PEER_ACTION_H;
    double y = row->y + (row->h - h) * 0.5;
    *cancel = (tr_rect_t){right - w, y, w, h};
    if (row->w >= 500.0) {
        *accept = *cancel;
        *refuse = (tr_rect_t){right - 2.0 * w - 8.0, y, w, h};
    } else { /* one above the other leaves room for the code */
        *accept = (tr_rect_t){right - w, row->y + 4.0, w, 22.0};
        *refuse = (tr_rect_t){right - w, row->y + 30.0, w, 22.0};
    }
}

tr_hit_t tr_panel_nearby_hit(const tr_panel_state_t *st, size_t index, const tr_rect_t *row,
                             double x, double y) {
    tr_rect_t refuse, accept, cancel;
    tr_panel_nearby_buttons(row, &refuse, &accept, &cancel);
    tr_hit_t h = {TR_HIT_NONE, (int)index};
    bool control = st->nearby[index].kind == TR_PANEL_NEARBY_CONTROL;
    if (control || st->nearby[index].kind == TR_PANEL_NEARBY_REQUEST) {
        if (inside(accept, x, y)) h.kind = control ? TR_HIT_NEARBY_ACCESS_ALLOW : TR_HIT_NEARBY_ACCEPT;
        if (inside(refuse, x, y)) h.kind = control ? TR_HIT_NEARBY_ACCESS_REFUSE : TR_HIT_NEARBY_REFUSE;
    }
    if (h.kind == TR_HIT_NONE) h.peer_index = -1;
    return h;
}

/* ---- drawing ---- */

void tr_panel_nearby_draw_icon(const tr_gfx_t *g, cairo_t *cr, double cx, double cy, bool phone, tr_rgba_t col) {
    if (!phone) {
        tr_panel_draw_icon_device(g, cr, cx, cy, true, col);
        return;
    }
    g->save(cr);
    tr_panel_set_color(g, cr, col);
    g->set_line_width(cr, 1.45);
    g->set_line_cap(cr, TR_CAIRO_LINE_CAP_ROUND);
    tr_panel_path_rounded_rect(g, cr, cx - 4.5, cy - 7.5, 9.0, 15.0, 2.0);
    g->stroke(cr);
    g->move_to(cr, cx - 1.0, cy + 4.8);
    g->line_to(cr, cx + 1.0, cy + 4.8);
    g->stroke(cr);
    g->restore(cr);
}

/* `parts` in one line. What does not fit is taken from the names: from part `last`,
 * then from part `first` once `last` has no more than half of their room. */
void tr_panel_nearby_draw_parts(const tr_gfx_t *g, cairo_t *cr, const char *const *parts, int count, int first,
                                int last, double x, double y, double w, tr_rgba_t col) {
    double widths[6], h, room = w - 2.0;
    for (int i = 0; i < count; ++i) {
        tr_panel_measure_text(g, cr, parts[i], &k_sub, 0.0, &widths[i], &h);
        if (i != first && i != last) room -= widths[i];
    }
    if (room < 0.0) room = 0.0;
    double other = first == last ? 0.0 : widths[first];
    if (other + widths[last] > room) {
        double half = room * 0.5;
        if (first != last && other > half) other = widths[last] > half ? half : room - widths[last];
        if (widths[last] > room - other) widths[last] = room - other;
        if (first != last) widths[first] = other;
    }
    for (int i = 0; i < count; ++i) {
        /* A little spare width: rounding must not shorten text that fits. */
        tr_panel_draw_text_box(g, cr, parts[i], x, y, widths[i] + 1.0, 16.0, &k_file, col);
        x += widths[i];
    }
}

/* Heading, code, size, name, files: what the sender chose comes last, and only that
 * is ever shortened. */
static void draw_request(const tr_gfx_t *g, cairo_t *cr, const tr_panel_nearby_row_t *r, double x, double y,
                         double w, const tr_palette_t *pal) {
    double code_w, size_w, dot_w, h;
    tr_panel_draw_text_box(g, cr, r->heading, x, y + 3.0, w, 17.0, &k_heading, pal->fg);
    tr_panel_measure_text(g, cr, r->detail, &k_sub, 0.0, &code_w, &h);
    tr_panel_measure_text(g, cr, r->size, &k_sub, 0.0, &size_w, &h);
    tr_panel_measure_text(g, cr, " · ", &k_sub, 0.0, &dot_w, &h);
    bool beside = code_w + dot_w + size_w + 2.0 <= w; /* or else the size starts the next line */
    tr_panel_draw_text_box(g, cr, r->detail, x, y + 20.0, code_w + 1.0, 16.0, &k_sub, pal->fg);
    if (beside) {
        tr_panel_draw_text_box(g, cr, " · ", x + code_w, y + 20.0, dot_w + 1.0, 16.0, &k_sub, pal->fg_secondary);
        tr_panel_draw_text_box(g, cr, r->size, x + code_w + dot_w, y + 20.0, size_w + 1.0, 16.0, &k_sub, pal->fg_secondary);
    }
    char lead[32], name[TR_NEARBY_DISPLAY_CAP], who[2 * TR_NEARBY_DISPLAY_CAP + 8], user[TR_NEARBY_DISPLAY_CAP];
    snprintf(lead, sizeof(lead), "%s%s", beside ? "" : r->size, beside ? "" : " · ");
    tr_nearby_quoted_name(r->name, name, sizeof(name));
    if (r->user[0]) { /* "Karim" · "Pixel 8": neither part can end its quotes */
        tr_nearby_quoted_name(r->user, user, sizeof(user));
        snprintf(who, sizeof(who), "%s · %s", user, name);
    } else {
        snprintf(who, sizeof(who), "%s", name);
    }
    bool files = r->kind == TR_PANEL_NEARBY_REQUEST;
    const char *const parts[] = {lead, who, files ? " · " : "", files ? r->file : "", files ? r->more : ""};
    tr_panel_nearby_draw_parts(g, cr, parts, 5, 1, files ? 3 : 1, x, y + 36.0, w, pal->fg_secondary);
}

static void draw_button(const tr_gfx_t *g, cairo_t *cr, tr_rect_t r, const char *label, tr_hit_kind_t kind,
                        size_t index, tr_hit_t hovered, tr_hit_t pressed, const tr_palette_t *pal) {
    bool hot = hovered.kind == kind && hovered.peer_index == (int)index;
    bool down = pressed.kind == kind && pressed.peer_index == (int)index;
    if (kind != TR_HIT_NEARBY_ACCEPT && kind != TR_HIT_NEARBY_ACCESS_ALLOW) {
        tr_panel_draw_secondary_btn(g, cr, r, label, false, hot, down, &k_button, pal);
        return;
    }
    tr_panel_draw_primary_btn_chrome(g, cr, r, 8.0,
                                     down ? pal->accent_press : hot ? pal->accent_hover : pal->accent, pal);
    tr_panel_draw_text_box(g, cr, label, r.x, r.y, r.w, r.h, &k_button, pal->accent_fg);
}

/* A request, or the line that says no device was found */
void tr_panel_nearby_draw_row(const tr_gfx_t *g, cairo_t *cr, const tr_palette_t *pal,
                              const tr_panel_state_t *st, size_t index, const tr_rect_t *row,
                              bool divider, tr_hit_t hovered, tr_hit_t pressed) {
    const tr_panel_nearby_row_t *r = &st->nearby[index];
    const tr_rgba_t none = tr_panel_rgba_make(0, 0, 0, 0);
    double x = row->x + TEXT_X, right = row->x + row->w - PAD, y = row->y;
    if (divider) tr_panel_draw_hline(g, cr, x, right, y + 0.5, pal->divider);

    bool found = r->kind != TR_PANEL_NEARBY_NONE;
    double cx = row->x + PAD + 17.0, cy = y + row->h * 0.5;
    tr_panel_fill_stroke_rounded_rect(g, cr, cx - 17.0, cy - 17.0, 34.0, 34.0, 9.0,
                                      found ? pal->accent_bg : tr_panel_rgba_with_alpha(pal->fg, 0.05), none, 0.0);
    tr_panel_nearby_draw_icon(g, cr, cx, cy, r->is_phone, found ? pal->accent_icon : pal->fg_muted);

    if (found) {
        bool control = r->kind == TR_PANEL_NEARBY_CONTROL;
        tr_hit_kind_t no = control ? TR_HIT_NEARBY_ACCESS_REFUSE : TR_HIT_NEARBY_REFUSE;
        tr_hit_kind_t yes = control ? TR_HIT_NEARBY_ACCESS_ALLOW : TR_HIT_NEARBY_ACCEPT;
        tr_rect_t refuse, accept, cancel;
        tr_panel_nearby_buttons(row, &refuse, &accept, &cancel);
        draw_request(g, cr, r, x, y, refuse.x - x - 12.0, pal);
        draw_button(g, cr, refuse, "Refuse", no, index, hovered, pressed, pal);
        draw_button(g, cr, accept, control ? "Allow" : "Accept", yes, index, hovered, pressed, pal);
        return;
    }
    tr_panel_draw_text_box(g, cr, r->name, x, y + 9.0, right - x, 21.0, &k_name, pal->fg_secondary);
    tr_panel_draw_text_box(g, cr, r->detail, x, y + 29.0, right - x, 18.0, &k_sub, pal->fg_muted);
}

void tr_panel_draw_toast(const tr_gfx_t *g, cairo_t *cr, const tr_layout_t *l,
                         const tr_palette_t *pal, const char *text) {
    static const tr_text_style_t style = {"Inter, Sans", 11.5, TR_PANGO_WEIGHT_SEMIBOLD,
                                          TR_PANGO_ALIGN_CENTER, TR_PANGO_ELLIPSIZE_END};
    char first[sizeof(((tr_panel_state_t *)0)->toast_text)];
    const char *second = "";
    double limit = l->content_w - 2.0 * TR_OUTER_MARGIN - 28.0, w = 0.0, w2 = 0.0, h = 0.0;
    snprintf(first, sizeof(first), "%s", text);
    tr_panel_measure_text(g, cr, first, &style, 0.0, &w, &h);
    /* Too long: break at the last space that lets the first line fit. */
    for (size_t i = strlen(first); w > limit && i-- > 1;) {
        if (first[i] != ' ') continue;
        first[i] = '\0';
        second = text + i + 1;
        tr_panel_measure_text(g, cr, first, &style, 0.0, &w, &h);
    }
    if (w > limit) w = limit;
    tr_panel_measure_text(g, cr, second, &style, 0.0, &w2, &h);
    if (w2 > limit) w2 = limit;
    double box_w = (w > w2 ? w : w2) + 28.0, box_h = second[0] ? 44.0 : 28.0;
    double x = l->content_x + (l->content_w - box_w) * 0.5, y = l->footer.y - box_h - 10.0;
    tr_panel_fill_stroke_rounded_rect(g, cr, x, y, box_w, box_h, 14.0, pal->fg,
                                      tr_panel_rgba_make(0, 0, 0, 0), 0.0);
    tr_panel_draw_text_box(g, cr, first, x + 12.0, y + (second[0] ? 6.0 : 0.0), box_w - 24.0,
                           second[0] ? 16.0 : box_h, &style, pal->bg);
    tr_panel_draw_text_box(g, cr, second, x + 12.0, y + 22.0, box_w - 24.0, 16.0, &style, pal->bg);
}
