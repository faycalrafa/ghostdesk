#include "tr_panel_rows.h"
#include "tr_panel_nearby.h"

#include <stdio.h>
#include <string.h>
#include <time.h>

#define TEXT_X 60.0
#define PAD ((double)TR_CARD_PAD - 1.0)

static const tr_text_style_t k_name = {"Inter, Sans", 13.5, TR_PANGO_WEIGHT_SEMIBOLD,
                                       TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END};
static const tr_text_style_t k_sub = {"Inter, Sans", 11.5, TR_PANGO_WEIGHT_NORMAL,
                                      TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END};
static const tr_text_style_t k_heading = {"Inter, Sans", 11.0, TR_PANGO_WEIGHT_SEMIBOLD,
                                          TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END};
static const tr_text_style_t k_button = {"Inter, Sans", 11.5, TR_PANGO_WEIGHT_SEMIBOLD,
                                         TR_PANGO_ALIGN_CENTER, TR_PANGO_ELLIPSIZE_END};

static bool inside(tr_rect_t r, double x, double y) {
    return x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h;
}

static bool asking(const tr_panel_state_t *st, const char *id) {
    for (size_t i = 0; i < sizeof(st->asking) / sizeof(st->asking[0]); ++i) {
        if (st->asking[i].id[0] && strcmp(st->asking[i].peer_id, id) == 0) return true;
    }
    for (size_t i = 0; i < st->access_count; ++i) {
        const tr_panel_access_t *a = &st->access[i];
        if (!a->incoming && strcmp(a->state, "waiting") == 0 && strcmp(a->peer_id, id) == 0) return true;
    }
    return false;
}

/* The one button of a device, session or transfer row */
typedef struct {
    const char *label; /* NULL for none */
    tr_hit_kind_t kind; /* TR_HIT_NONE while it only says something */
    int index;
} button_t;

static button_t button_of(const tr_panel_state_t *st, const tr_panel_row_t *row) {
    if (row->session >= 0) return (button_t){"Disconnect", TR_HIT_SESSION_DISCONNECT, row->session};
    if (row->transfer >= 0) return (button_t){"Cancel", TR_HIT_NEARBY_CANCEL, row->transfer};
    if (row->nearby < 0) return (button_t){NULL, TR_HIT_NONE, -1};
    const tr_panel_nearby_row_t *d = &st->nearby[row->nearby];
    if (d->removed) return (button_t){"Pair again", TR_HIT_NEARBY_PAIR, row->nearby};
    if (d->is_phone) return (button_t){NULL, TR_HIT_NONE, -1};
    if (asking(st, d->id)) return (button_t){"Asking…", TR_HIT_NONE, row->nearby};
    return (button_t){d->paired ? "Connect" : "Ask to connect", TR_HIT_NEARBY_CONNECT, row->nearby};
}

/* The button of a device's page, at the right of its row; the other button makes room. */
static tr_rect_t more_rect(const tr_rect_t *r) {
    tr_rect_t m = tr_panel_peer_action_btn_rect(r);
    m.x += m.w - 28.0;
    m.w = 28.0;
    return m;
}

static tr_rect_t row_button_rect(const tr_panel_row_t *row, const tr_rect_t *r) {
    tr_rect_t btn = tr_panel_peer_action_btn_rect(r);
    if (row->nearby >= 0) btn.x -= 36.0;
    return btn;
}

/* ---- hits ---- */

static tr_hit_t peer_hit(const tr_panel_state_t *st, const tr_panel_row_t *row, const tr_rect_t *r, double x,
                         double y) {
    tr_hit_t h = {TR_HIT_NONE, -1};
    const tr_panel_peer_t *peer = &st->peers[row->peer];
    bool has_action = row->session >= 0 || peer->online || peer->can_wake;
    tr_rect_t btn = tr_panel_peer_action_btn_rect(r);
    tr_rect_t name = tr_panel_peer_name_hit_rect(r, &btn);
    if (!has_action) {
        double est = (double)strlen(peer->hostname) * 8.5 + 8.0;
        if (est < 24.0) est = 24.0;
        if (est < name.w) name.w = est;
    }
    h.peer_index = row->peer;
    if (has_action && inside(btn, x, y)) {
        if (row->session >= 0) return (tr_hit_t){TR_HIT_SESSION_DISCONNECT, row->session};
        h.kind = TR_HIT_PEER_ACTION;
    } else if (peer->url[0] && inside(name, x, y)) {
        h.kind = TR_HIT_PEER_NAME;
    } else if (row->session < 0) {
        h.kind = TR_HIT_PEER_ROW;
    }
    return h;
}

tr_hit_t tr_panel_rows_hit(const tr_layout_t *l, const tr_panel_state_t *st, double scroll_y, double x, double y) {
    const tr_hit_t none = {TR_HIT_NONE, -1};
    for (size_t i = 0; i < st->row_count; ++i) {
        const tr_panel_row_t *row = &st->rows[i];
        tr_rect_t r = tr_panel_row_rect(l, st, i, scroll_y);
        if (!inside(r, x, y)) continue;
        switch (row->kind) {
        case TR_PANEL_ROW_REQUEST:
            return tr_panel_nearby_hit(st, (size_t)row->nearby, &r, x, y);
        case TR_PANEL_ROW_PEER:
            return peer_hit(st, row, &r, x, y);
        case TR_PANEL_ROW_DEVICE:
        case TR_PANEL_ROW_SESSION:
        case TR_PANEL_ROW_TRANSFER: {
            button_t b = button_of(st, row);
            tr_rect_t btn = row_button_rect(row, &r);
            if (row->nearby >= 0 && inside(more_rect(&r), x, y)) return (tr_hit_t){TR_HIT_NEARBY_MORE, row->nearby};
            if (b.label && b.kind != TR_HIT_NONE && inside(btn, x, y)) return (tr_hit_t){b.kind, b.index};
            return row->kind == TR_PANEL_ROW_DEVICE ? (tr_hit_t){TR_HIT_NEARBY_ROW, row->nearby} : none;
        }
        case TR_PANEL_ROW_HEADING:
        case TR_PANEL_ROW_NONE:
            return none;
        }
    }
    return none;
}

const char *tr_panel_rows_device_at(const tr_layout_t *l, const tr_panel_state_t *st, double scroll_y, double y) {
    for (size_t i = 0; i < st->row_count; ++i) {
        tr_rect_t r = tr_panel_row_rect(l, st, i, scroll_y);
        if (st->rows[i].kind == TR_PANEL_ROW_DEVICE && y >= r.y && y <= r.y + r.h) {
            return st->nearby[st->rows[i].nearby].id;
        }
    }
    return "";
}

/* ---- drawing ---- */

typedef struct {
    const tr_gfx_t *g;
    cairo_t *cr;
    const tr_palette_t *pal;
    const tr_panel_state_t *st;
    tr_hit_t hovered, pressed;
    int64_t now_ms;
} draw_t;

static bool is_hit(tr_hit_t h, tr_hit_kind_t kind, int index) { return h.kind == kind && h.peer_index == index; }

static void draw_button(const draw_t *d, tr_rect_t r, const char *label, bool disabled, tr_hit_kind_t kind,
                        int index) {
    tr_panel_draw_secondary_btn(d->g, d->cr, r, label, disabled, !disabled && is_hit(d->hovered, kind, index),
                                !disabled && is_hit(d->pressed, kind, index), &k_button, d->pal);
}

static void tile(const draw_t *d, const tr_rect_t *row, tr_rgba_t fill, tr_rgba_t border) {
    tr_panel_fill_stroke_rounded_rect(d->g, d->cr, row->x + PAD, row->y + (row->h - 34.0) * 0.5, 34.0, 34.0, 9.0,
                                      fill, border, border.a > 0.0 ? 1.0 : 0.0);
}

/* "Controlling this computer · 1920x1200 · 60fps", with the percentage of a transfer. The
 * picture's size gives way where there is no room for all of it. */
static void draw_session(const draw_t *d, const tr_panel_session_t *s, int percent, double x, double y, double w) {
    bool up = strcmp(s->connection_state, "connected") == 0;
    const char *what = up ? "Controlling this computer" : "Connecting…";
    char tail[24] = "", line[160];
    double need = 0.0, h = 0.0;
    if (percent >= 0) snprintf(tail, sizeof(tail), " · %d%%", percent);
    if (s->width && s->height && s->fps > 0) {
        snprintf(line, sizeof(line), "%s · %ux%u · %dfps%s", what, s->width, s->height, s->fps, tail);
        tr_panel_measure_text(d->g, d->cr, line, &k_sub, 0.0, &need, &h);
    }
    if (need == 0.0 || need > w - 16.0) snprintf(line, sizeof(line), "%s%s", what, tail); /* 16: the dot */
    tr_panel_draw_dot_label(d->g, d->cr, x, y, w, d->pal->emerald, d->pal->emerald_fg, line, &k_sub);
}

/* A line that is shortened by its last part when there is no room for all of it */
static void draw_line(const draw_t *d, const char *text, const char *more, double x, double y, double w,
                      tr_rgba_t col) {
    char line[160];
    double need = 0.0, h = 0.0;
    snprintf(line, sizeof(line), "%s%s", text, more);
    tr_panel_measure_text(d->g, d->cr, line, &k_sub, 0.0, &need, &h);
    tr_panel_draw_text_box(d->g, d->cr, need > w ? text : line, x, y, w, 18.0, &k_sub, col);
}

/* The second line of a device, led by the way to it when that is not the local network. */
static void draw_state(const draw_t *d, const tr_panel_nearby_row_t *dev, const char *text, const char *more,
                       double x, double y, double w, tr_rgba_t col) {
    char line[128];
    snprintf(line, sizeof(line), "%s%s%s", dev->route, dev->route[0] ? " · " : "", text);
    draw_line(d, line, more, x, y, w, col);
}

static void draw_device(const draw_t *d, const tr_panel_row_t *row, const tr_rect_t *r) {
    const tr_palette_t *pal = d->pal;
    const tr_panel_state_t *st = d->st;
    const tr_panel_nearby_row_t *dev = row->nearby >= 0 ? &st->nearby[row->nearby] : NULL;
    const tr_panel_nearby_row_t *move = row->transfer >= 0 ? &st->nearby[row->transfer] : NULL;
    const tr_panel_session_t *s = row->session >= 0 ? &st->connected_sessions[row->session] : NULL;
    const tr_rgba_t none = tr_panel_rgba_make(0, 0, 0, 0);
    if (dev && strcmp(st->nearby_drop_id, dev->id) == 0) {
        tr_panel_fill_stroke_rounded_rect(d->g, d->cr, r->x + 4.0, r->y + 3.0, r->w - 8.0, r->h - 6.0, 9.0,
                                          pal->hover, pal->accent, 1.5);
    }
    bool phone = (dev && dev->is_phone) || (move && move->is_phone);
    if (s) {
        tile(d, r, pal->emerald_bg, pal->emerald_border);
    } else {
        tile(d, r, pal->accent_bg, none);
    }
    tr_panel_nearby_draw_icon(d->g, d->cr, r->x + PAD + 17.0, r->y + r->h * 0.5, phone,
                              s ? pal->emerald : pal->accent_icon);

    button_t b = button_of(st, row);
    tr_rect_t btn = row_button_rect(row, r);
    double right = b.label ? btn.x - 12.0 : dev ? more_rect(r).x - 12.0 : r->x + r->w - PAD;
    double x = r->x + TEXT_X, w = right - x;
    const char *name = dev ? dev->name : row->label[0] ? row->label : move ? move->name : "";
    bool bar = !s && move && move->percent >= 0;
    tr_panel_draw_text_box(d->g, d->cr, name, x, r->y + (bar ? 5.0 : 9.0), w, 20.0, &k_name, pal->fg);
    double y = r->y + (bar ? 25.0 : 29.0);
    if (s) {
        draw_session(d, s, move ? move->percent : -1, x, y, w);
    } else if (bar) {
        const char *const parts[] = {move->detail, move->file, move->more};
        tr_panel_nearby_draw_parts(d->g, d->cr, parts, 3, 1, 1, x, y, w, pal->fg_secondary);
        tr_panel_fill_stroke_rounded_rect(d->g, d->cr, x, r->y + 45.0, w, 3.0, 1.5,
                                          tr_panel_rgba_with_alpha(pal->fg, 0.16), none, 0.0);
        double filled = w * move->percent / 100.0;
        if (filled >= 3.0) {
            tr_panel_fill_stroke_rounded_rect(d->g, d->cr, x, r->y + 45.0, filled, 3.0, 1.5, pal->accent, none, 0.0);
        }
    } else if (move) {
        draw_line(d, move->detail, "", x, y, w, pal->fg_secondary);
    } else if (dev->removed) {
        draw_state(d, dev, "Removed", "", x, y, w, pal->fg_secondary);
    } else if (dev->mismatch) {
        draw_state(d, dev, "Your username, but another passkey", "", x, y, w, pal->warning);
    } else if (!dev->paired && tr_panel_rows_lookalike(st, dev->id, dev->user)) {
        draw_state(d, dev, "Not one of your devices", " · uses your username", x, y, w, pal->warning);
    } else {
        draw_state(d, dev, dev->paired ? "Ready" : "Files need their OK", " · Drop files here", x, y, w,
                  pal->fg_secondary);
    }
    if (b.label) draw_button(d, btn, b.label, b.kind == TR_HIT_NONE, b.kind, b.index);
    if (dev) draw_button(d, more_rect(r), "⋯", false, TR_HIT_NEARBY_MORE, row->nearby);
}

static void offline_line(const tr_panel_peer_t *peer, char *out, size_t cap) {
    if (peer->last_seen_epoch <= 0) {
        snprintf(out, cap, "Offline");
        return;
    }
    int64_t now = (int64_t)time(NULL);
    int64_t gone = now > peer->last_seen_epoch ? now - peer->last_seen_epoch : 0;
    if (gone < 60) snprintf(out, cap, "Offline · just now");
    else if (gone < 3600) snprintf(out, cap, "Offline · %lldm ago", (long long)(gone / 60));
    else if (gone < 86400) snprintf(out, cap, "Offline · %lldh ago", (long long)(gone / 3600));
    else snprintf(out, cap, "Offline · %lldd ago", (long long)(gone / 86400));
}

/* How far away an online computer is */
static void draw_latency(const draw_t *d, const tr_panel_peer_t *peer, double x, double row_y, double w) {
    const tr_palette_t *pal = d->pal;
    int bars = 3;
    if (peer->latency_ms >= 0) {
        bars = (peer->latency_ms < 60) ? 3 : (peer->latency_ms < 150 ? 2 : 1);
    } else if (peer->is_relayed) {
        bars = 2;
    }
    tr_panel_draw_signal_bars(d->g, d->cr, x, row_y + 42.5, bars, peer->is_relayed ? pal->warning : pal->emerald,
                              tr_panel_rgba_with_alpha(pal->fg, 0.18));
    char sub[96];
    if (peer->latency_ms >= 0 && peer->is_relayed && peer->relay[0]) {
        snprintf(sub, sizeof(sub), "%d ms · DERP (%s)", peer->latency_ms, peer->relay);
    } else if (peer->latency_ms >= 0) {
        snprintf(sub, sizeof(sub), "%d ms", peer->latency_ms);
    } else if (peer->is_relayed && peer->relay[0]) {
        snprintf(sub, sizeof(sub), "DERP (%s)", peer->relay);
    } else {
        snprintf(sub, sizeof(sub), "Online");
    }
    double sub_x = x + 15.0, room = w - 15.0;
    if (!peer->is_relayed) {
        tr_panel_draw_text_box(d->g, d->cr, sub, sub_x, row_y + 29.0, room, 18.0, &k_sub, pal->fg_secondary);
        return;
    }
    double tw = 0.0, th = 0.0, max = room - 16.0 < 30.0 ? 30.0 : room - 16.0;
    tr_panel_measure_text(d->g, d->cr, sub, &k_sub, max, &tw, &th);
    tr_panel_draw_text_box(d->g, d->cr, sub, sub_x, row_y + 29.0, max, 18.0, &k_sub, pal->warning);
    tr_panel_draw_icon_question_circle(d->g, d->cr, sub_x + tw + 9.0, row_y + 38.0, pal->warning);
}

static void draw_peer(const draw_t *d, const tr_panel_row_t *row, const tr_rect_t *r) {
    const tr_palette_t *pal = d->pal;
    const tr_panel_peer_t *peer = &d->st->peers[row->peer];
    const tr_panel_session_t *s = row->session >= 0 ? &d->st->connected_sessions[row->session] : NULL;
    int i = row->peer;
    if (is_hit(d->hovered, TR_HIT_PEER_ROW, i) || is_hit(d->hovered, TR_HIT_PEER_NAME, i) ||
        is_hit(d->hovered, TR_HIT_PEER_ACTION, i)) {
        tr_panel_set_color(d->g, d->cr, pal->hover);
        d->g->rectangle(d->cr, r->x, r->y, r->w, r->h);
        d->g->fill(d->cr);
    }
    tile(d, r, peer->online ? pal->accent_bg : tr_panel_rgba_with_alpha(pal->fg, 0.05),
         tr_panel_rgba_make(0, 0, 0, 0));
    tr_panel_draw_icon_device(d->g, d->cr, r->x + PAD + 17.0, r->y + r->h * 0.5, peer->is_desktop,
                              peer->online ? pal->accent_icon : pal->fg_muted);

    bool has_action = s || peer->online || peer->can_wake;
    tr_rect_t btn = tr_panel_peer_action_btn_rect(r);
    double x = r->x + TEXT_X, w = (has_action ? btn.x - 12.0 : r->x + r->w - PAD) - x;
    tr_panel_draw_text_box(d->g, d->cr, peer->hostname, x, r->y + 9.0, w, 21.0, &k_name,
                           peer->online ? pal->fg : pal->fg_secondary);
    double y = r->y + 29.0;
    if (s) {
        draw_session(d, s, -1, x, y, w);
    } else if (d->now_ms < peer->copied_until_ms) {
        tr_panel_draw_dot_label(d->g, d->cr, x, y, w, pal->emerald, pal->emerald_fg, "Copied", &k_sub);
    } else if (!peer->online && peer->wake_feedback[0] && d->now_ms < peer->wake_feedback_until_ms) {
        tr_rgba_t col = peer->wake_feedback_is_err ? pal->warning : pal->emerald_fg;
        tr_panel_draw_dot_label(d->g, d->cr, x, y, w, col, col, peer->wake_feedback, &k_sub);
    } else if (peer->incoming) {
        tr_panel_draw_dot_label(d->g, d->cr, x, y, w, pal->accent, pal->accent_icon, "Controlling this PC", &k_sub);
    } else if (peer->online) {
        draw_latency(d, peer, x, r->y, w);
    } else {
        char line[64];
        offline_line(peer, line, sizeof(line));
        tr_panel_draw_dot_label(d->g, d->cr, x, y, w, pal->fg_muted, pal->fg_muted, line, &k_sub);
    }

    if (s) {
        draw_button(d, btn, "Disconnect", false, TR_HIT_SESSION_DISCONNECT, row->session);
    } else if (peer->online) {
        bool busy = d->now_ms < peer->connecting_until_ms;
        draw_button(d, btn, busy ? "Connecting..." : (peer->viewing ? "Show" : "Connect"), busy, TR_HIT_PEER_ACTION, i);
    } else if (peer->can_wake) {
        bool busy = d->now_ms < peer->waking_until_ms;
        draw_button(d, btn, busy ? "Waking..." : "Wake", busy, TR_HIT_PEER_ACTION, i);
    }
}

void tr_panel_rows_draw(const tr_gfx_t *g, cairo_t *cr, const tr_layout_t *l, const tr_palette_t *pal,
                        const tr_panel_state_t *st, double scroll_y, tr_hit_t hovered, tr_hit_t pressed,
                        int64_t now_ms) {
    const draw_t d = {g, cr, pal, st, hovered, pressed, now_ms};
    for (size_t i = 0; i < st->row_count; ++i) {
        const tr_panel_row_t *row = &st->rows[i];
        tr_rect_t r = tr_panel_row_rect(l, st, i, scroll_y);
        if (r.y + r.h < l->peers_card.y || r.y > l->peers_card.y + l->peers_card.h) continue;
        bool divider = i > 0 && st->rows[i - 1].kind != TR_PANEL_ROW_HEADING;
        if (row->kind == TR_PANEL_ROW_HEADING) {
            if (divider) tr_panel_draw_hline(g, cr, r.x + PAD, r.x + r.w - PAD, r.y + 0.5, pal->divider);
            tr_panel_draw_text_box(g, cr, row->label, r.x + PAD, r.y + 5.0, r.w - 2.0 * PAD, 18.0, &k_heading,
                                   pal->fg_muted);
            continue;
        }
        if (row->kind == TR_PANEL_ROW_REQUEST || row->kind == TR_PANEL_ROW_NONE) {
            tr_panel_nearby_draw_row(g, cr, pal, st, (size_t)row->nearby, &r, divider, hovered, pressed);
            continue;
        }
        if (divider) tr_panel_draw_hline(g, cr, r.x + TEXT_X, r.x + r.w - PAD, r.y + 0.5, pal->divider);
        if (row->kind == TR_PANEL_ROW_PEER) {
            draw_peer(&d, row, &r);
        } else {
            draw_device(&d, row, &r);
        }
    }
}
