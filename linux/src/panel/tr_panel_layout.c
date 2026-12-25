#include "tr_panel_nearby.h"
#include "tr_panel_pairing.h"

#include <ctype.h>
#include <math.h>
#include <string.h>

tr_rgba_t tr_panel_rgba_make(double r, double g, double b, double a) { tr_rgba_t c = { r, g, b, a }; return c; }
tr_rgba_t tr_panel_rgba_with_alpha(tr_rgba_t c, double a) { c.a = a; return c; }
static tr_rgba_t rgba_mix(tr_rgba_t a, tr_rgba_t b, double t) {
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    tr_rgba_t out = { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t };
    return out;
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static bool parse_hex_color(const char *s, tr_rgba_t *out) {
    if (!s || s[0] != '#') return false;
    size_t len = strlen(s);
    if (len == 4) {
        int r = hex_nibble(s[1]), g = hex_nibble(s[2]), b = hex_nibble(s[3]);
        if (r < 0 || g < 0 || b < 0) return false;
        *out = tr_panel_rgba_make((r * 17) / 255.0, (g * 17) / 255.0, (b * 17) / 255.0, 1.0);
        return true;
    }
    if (len == 7 || len == 9) {
        int v[8];
        for (size_t i = 0; i < len - 1; ++i) {
            v[i] = hex_nibble(s[1 + i]);
            if (v[i] < 0) return false;
        }
        double r = (v[0] * 16 + v[1]) / 255.0;
        double g = (v[2] * 16 + v[3]) / 255.0;
        double b = (v[4] * 16 + v[5]) / 255.0;
        double a = (len == 9) ? ((v[6] * 16 + v[7]) / 255.0) : 1.0;
        *out = tr_panel_rgba_make(r, g, b, a);
        return true;
    }
    return false;
}

static double srgb_linearize(double c) {
    return (c <= 0.04045) ? (c / 12.92) : pow((c + 0.055) / 1.055, 2.4);
}

static double relative_luminance(tr_rgba_t c) {
    return 0.2126 * srgb_linearize(c.r)
         + 0.7152 * srgb_linearize(c.g)
         + 0.0722 * srgb_linearize(c.b);
}

static double contrast_ratio(tr_rgba_t a, tr_rgba_t b) {
    double la = relative_luminance(a);
    double lb = relative_luminance(b);
    double hi = (la > lb) ? la : lb;
    double lo = (la > lb) ? lb : la;
    return (hi + 0.05) / (lo + 0.05);
}

tr_rgba_t tr_panel_pick_wcag_button_fg(tr_rgba_t button_bg) {
    tr_rgba_t light_fg = tr_panel_rgba_make(1.0, 1.0, 1.0, 1.0);
    tr_rgba_t dark_fg = tr_panel_rgba_make(15.0 / 255.0, 17.0 / 255.0, 22.0 / 255.0, 1.0);
    return (contrast_ratio(button_bg, light_fg) >= contrast_ratio(button_bg, dark_fg))
        ? light_fg
        : dark_fg;
}

static void format_theme_display_name(const char *raw, char *out, size_t cap) {
    if (!raw || !raw[0]) {
        out[0] = '\0';
        return;
    }
    size_t j = 0;
    bool cap_next = true;
    for (size_t i = 0; raw[i] && j + 1 < cap; ++i) {
        char ch = raw[i];
        if (ch == '-' || ch == '_' || ch == ' ') {
            out[j++] = ' ';
            cap_next = true;
        } else {
            out[j++] = cap_next ? (char)toupper((unsigned char)ch) : ch;
            cap_next = false;
        }
    }
    out[j] = '\0';
}

void tr_panel_build_palette(const tr_omarchy_theme_t *theme, tr_palette_t *p) {
    memset(p, 0, sizeof(*p));

    /* GhostDesk Linear / Obsidian Dark monochrome palette (#111113 canvas, #1B1B1E surface, #E4E4E7 fg, #F4F4F5 CTA) */
    tr_rgba_t bg = tr_panel_rgba_make(0x11 / 255.0, 0x11 / 255.0, 0x13 / 255.0, 1.0);
    tr_rgba_t fg = tr_panel_rgba_make(0xE4 / 255.0, 0xE4 / 255.0, 0xE7 / 255.0, 1.0);
    tr_rgba_t accent = tr_panel_rgba_make(0xF4 / 255.0, 0xF4 / 255.0, 0xF5 / 255.0, 1.0);
    tr_rgba_t emerald = tr_panel_rgba_make(0x4A / 255.0, 0xDE / 255.0, 0x80 / 255.0, 1.0);
    tr_rgba_t warning = tr_panel_rgba_make(0x8F / 255.0, 0xB2 / 255.0, 0xF2 / 255.0, 1.0);
    tr_rgba_t destructive = tr_panel_rgba_make(0xF8 / 255.0, 0x71 / 255.0, 0x71 / 255.0, 1.0);

    if (theme && theme->detected) {
        p->omarchy_detected = true;
        format_theme_display_name(theme->theme_name, p->theme_name, sizeof(p->theme_name));
    }

    p->is_light = false;
    p->bg = bg;
    p->fg = fg;
    p->fg_secondary = tr_panel_rgba_make(0xE4 / 255.0, 0xE4 / 255.0, 0xE7 / 255.0, 0.78);
    p->fg_muted = tr_panel_rgba_make(0x8E / 255.0, 0x8E / 255.0, 0x93 / 255.0, 1.0);

    p->surface = tr_panel_rgba_make(0x1B / 255.0, 0x1B / 255.0, 0x1E / 255.0, 1.0);
    p->surface_alt = tr_panel_rgba_make(0x17 / 255.0, 0x17 / 255.0, 0x19 / 255.0, 1.0);
    p->seg_active = tr_panel_rgba_make(0x26 / 255.0, 0x26 / 255.0, 0x29 / 255.0, 1.0);
    p->seg_track = tr_panel_rgba_make(0x17 / 255.0, 0x17 / 255.0, 0x19 / 255.0, 1.0);
    p->hover = tr_panel_rgba_make(0x26 / 255.0, 0x26 / 255.0, 0x29 / 255.0, 1.0);
    p->press = tr_panel_rgba_make(0x2E / 255.0, 0x2E / 255.0, 0x32 / 255.0, 1.0);
    p->border = tr_panel_rgba_make(1.0, 1.0, 1.0, 0.08);
    p->border_strong = tr_panel_rgba_make(1.0, 1.0, 1.0, 0.14);
    p->divider = tr_panel_rgba_make(1.0, 1.0, 1.0, 0.06);

    p->accent = accent;
    p->accent_hover = tr_panel_rgba_make(0xE4 / 255.0, 0xE4 / 255.0, 0xE7 / 255.0, 1.0);
    p->accent_press = tr_panel_rgba_make(0xD4 / 255.0, 0xD4 / 255.0, 0xD8 / 255.0, 1.0);
    p->accent_fg = tr_panel_rgba_make(0x11 / 255.0, 0x11 / 255.0, 0x13 / 255.0, 1.0);
    p->accent_bg = tr_panel_rgba_make(1.0, 1.0, 1.0, 0.07);
    p->accent_icon = tr_panel_rgba_make(0x8F / 255.0, 0xB2 / 255.0, 0xF2 / 255.0, 1.0);

    p->btn_secondary = tr_panel_rgba_make(0x26 / 255.0, 0x26 / 255.0, 0x29 / 255.0, 1.0);
    p->btn_secondary_hover = tr_panel_rgba_make(0x2E / 255.0, 0x2E / 255.0, 0x32 / 255.0, 1.0);
    p->btn_secondary_press = tr_panel_rgba_make(0x1E / 255.0, 0x1E / 255.0, 0x21 / 255.0, 1.0);
    p->btn_secondary_border = tr_panel_rgba_make(1.0, 1.0, 1.0, 0.08);
    p->btn_secondary_fg = fg;

    p->emerald = emerald;
    p->emerald_bg = tr_panel_rgba_with_alpha(emerald, 0.12);
    p->emerald_border = tr_panel_rgba_with_alpha(emerald, 0.24);
    p->emerald_fg = emerald;

    p->warning = warning;
    p->warning_bg = tr_panel_rgba_make(1.0, 1.0, 1.0, 0.07);
    p->warning_border = tr_panel_rgba_make(1.0, 1.0, 1.0, 0.08);
    p->destructive = destructive;
    p->shadow = tr_panel_rgba_make(0.0, 0.0, 0.0, 0.0);
    (void)rgba_mix;
    (void)contrast_ratio;
    (void)relative_luminance;
    (void)parse_hex_color;
}

static bool rect_contains(tr_rect_t r, double x, double y) {
    return x >= r.x && x <= (r.x + r.w) && y >= r.y && y <= (r.y + r.h);
}

int tr_panel_compute_shadow_pad(bool compositor_sized, bool server_decorations, bool is_omarchy_hypr) {
    if (compositor_sized || server_decorations || is_omarchy_hypr) return 0;
    return TR_SHADOW_PAD;
}

void tr_panel_preferred_size(const tr_panel_state_t *st, int *out_w, int *out_h) {
    int w = TR_PANEL_DEFAULT_W;
    int share_h = (st && st->direct_enabled) ? (67 + TR_CARD_PAD + TR_QR_SIZE + TR_CARD_PAD) : 72;
    int peers_y = 80 + share_h + 18 + 24 + (st && st->nearby_code[0] ? TR_NEARBY_CODE_H : 0);
    int peers_h = 72;
    size_t total_rows = st ? tr_panel_row_count(st) : 0;
    if (total_rows > 0) {
        if (total_rows > 16) total_rows = 16;
        peers_h = (int)total_rows * TR_PEER_ROW_H + 2 * TR_PEERS_PAD_Y;
    }
    int h = peers_y + peers_h + 14 + TR_FOOTER_H;
    if (h < TR_PANEL_MIN_H) h = TR_PANEL_MIN_H;
    if (h > TR_PANEL_MAX_H) h = TR_PANEL_MAX_H;
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
}

void tr_panel_compute_layout(int w, int h, const tr_panel_state_t *st, tr_layout_t *l) {
    memset(l, 0, sizeof(*l));
    l->width = w;
    l->height = h;

    double content_w = (w > TR_PANEL_MAX_W) ? (double)TR_PANEL_MAX_W : (double)w;
    double content_h = (h > TR_PANEL_MAX_H) ? (double)TR_PANEL_MAX_H : (double)h;
    double ox = floor(((double)w - content_w) * 0.5);
    double oy = floor(((double)h - content_h) * 0.5);
    if (ox < 0.0) ox = 0.0;
    if (oy < 0.0) oy = 0.0;
    l->content_x = ox;
    l->content_y = oy;
    l->content_w = content_w;
    l->content_h = content_h;

    double m = (double)TR_OUTER_MARGIN;
    double cw = content_w - 2.0 * m;

    /* 1. Fixed Header (46px): Left status pill | Centered GhostDesk title | Right Start/Stop + close */
    l->header = (tr_rect_t){ ox, oy, content_w, (double)TR_HEADER_H };
    l->seg_track = (tr_rect_t){ 0.0, 0.0, 0.0, 0.0 };
    l->tab_tailscale = (tr_rect_t){ 0.0, 0.0, 0.0, 0.0 };
    l->tab_direct = (tr_rect_t){ 0.0, 0.0, 0.0, 0.0 };

    if (st && st->server_decorations) {
        l->close_btn = (tr_rect_t){ 0.0, 0.0, 0.0, 0.0 };
        l->host_toggle_btn = (tr_rect_t){ ox + content_w - m - 56.0, oy + 11.0, 56.0, 24.0 };
    } else {
        l->close_btn = (tr_rect_t){ ox + content_w - m - 26.0, oy + 10.0, 26.0, 26.0 };
        l->host_toggle_btn = (tr_rect_t){ ox + content_w - m - 26.0 - 8.0 - 56.0, oy + 11.0, 56.0, 24.0 };
    }

    /* 2. Unified Share Card (Direct Network / LAN / VPN) */
    l->share_title_y = oy + 54.0;
    double share_y = oy + 80.0;
    double pad = (double)TR_CARD_PAD;
    double qr_sz = (double)TR_QR_SIZE;
    double share_h = (st && st->direct_enabled) ? (67.0 + pad + qr_sz + pad) : 72.0;
    l->share_card = (tr_rect_t){ ox + m, share_y, cw, share_h };
    double info_btn_w = 116.0;

    /* Direct Network (LAN / VPN) Share Card controls */
    l->direct_toggle = (tr_rect_t){
        l->share_card.x + l->share_card.w - pad - 38.0,
        l->share_card.y + 24.0,
        38.0, 22.0
    };
    l->direct_port_pill = (tr_rect_t){
        l->share_card.x + pad + 52.0 + 114.0,
        l->share_card.y + 16.0,
        54.0, 20.0
    };
    l->direct_qr = (tr_rect_t){
        l->share_card.x + l->share_card.w - pad - qr_sz,
        l->share_card.y + 67.0 + pad,
        qr_sz, qr_sz
    };
    double addr_w = l->direct_qr.x - (l->share_card.x + pad) - 16.0;
    if (addr_w > 224.0) addr_w = 224.0;
    if (addr_w < 120.0) addr_w = 120.0;
    l->direct_addr = (tr_rect_t){
        l->share_card.x + pad,
        l->direct_qr.y + 8.0,
        addr_w, 30.0
    };
    if (st && st->addr_dropdown_open && st->direct_addr_count > 1) {
        double mw = (addr_w > 190.0) ? addr_w : 190.0;
        double mh = (double)st->direct_addr_count * 30.0 + 8.0;
        l->direct_addr_menu = (tr_rect_t){ l->direct_addr.x, l->direct_addr.y + l->direct_addr.h + 4.0, mw, mh };
    }
    bool dn_ready = st && st->direct_url[0] && !st->direct_error[0];
    l->direct_copy = (tr_rect_t){
        l->share_card.x + pad,
        l->direct_addr.y + l->direct_addr.h + 10.0,
        dn_ready ? 122.0 : info_btn_w, 32.0
    };
    l->direct_rotate = (tr_rect_t){
        l->direct_copy.x + l->direct_copy.w + 8.0,
        l->direct_copy.y,
        34.0, 32.0
    };

    /* 3. Footer Bar (bottom 44px) */
    l->footer = (tr_rect_t){ ox, oy + content_h - (double)TR_FOOTER_H, content_w, (double)TR_FOOTER_H };

    /* 4. My Devices Section */
    l->peers_title_y = l->share_card.y + l->share_card.h + 18.0;
    if (st && st->nearby_available) {
        l->nearby_settings = (tr_rect_t){ ox + m + cw - 238.0, l->peers_title_y - 2.0, 238.0, 22.0 };
        if (st->nearby_code[0]) {
            l->nearby_paired = (tr_rect_t){ ox + m + cw - 100.0, l->peers_title_y + 20.0, 100.0, (double)TR_NEARBY_CODE_H };
        }
    }
    double peers_y = l->peers_title_y + 24.0 + (st && st->nearby_code[0] ? TR_NEARBY_CODE_H : 0);
    double peers_h = l->footer.y - 14.0 - peers_y;
    if (peers_h < 72.0) peers_h = 72.0;
    l->peers_card = (tr_rect_t){ ox + m, peers_y, cw, peers_h };

    /* 5. Footer controls: Left version or update pill | Right Launch at Login checkbox */
    bool has_update = (st && st->update_available && st->update_latest[0]);
    l->footer_version = (tr_rect_t){
        ox + (has_update ? m : (m - 6.0)),
        l->footer.y + ((double)TR_FOOTER_H - 24.0) * 0.5,
        88.0, 24.0
    };
    double login_w = 114.0;
    l->launch_login_hit = (tr_rect_t){
        ox + content_w - m - login_w,
        l->footer.y + ((double)TR_FOOTER_H - 24.0) * 0.5,
        login_w, 24.0
    };
    l->launch_login_box = (tr_rect_t){
        l->launch_login_hit.x,
        l->footer.y + ((double)TR_FOOTER_H - 15.0) * 0.5,
        15.0, 15.0
    };

    if (st && st->update_sheet_open) {
        double sw = content_w - 48.0;
        if (sw > 344.0) sw = 344.0;
        if (sw < 280.0) sw = 280.0;
        double sh = 244.0;
        if (sh > content_h - 64.0) sh = content_h - 64.0;
        double sx = floor(ox + (content_w - sw) * 0.5);
        double sy = floor(oy + (content_h - sh) * 0.5);
        l->update_sheet_card = (tr_rect_t){ sx, sy, sw, sh };

        double pad_s = 18.0;
        double btn_h = 32.0;
        double now_w = 122.0;
        double later_w = 84.0;
        double btn_y = sy + sh - pad_s - btn_h;
        l->update_sheet_now_btn = (tr_rect_t){ sx + sw - pad_s - now_w, btn_y, now_w, btn_h };
        l->update_sheet_later_btn = (tr_rect_t){ l->update_sheet_now_btn.x - 10.0 - later_w, btn_y, later_w, btn_h };
    }
    if (st && st->issue_sheet_open) {
        double sw = content_w - 40.0;
        if (sw > 392.0) sw = 392.0;
        if (sw < 300.0) sw = 300.0;
        double sh = 260.0;
        if (sh > content_h - 60.0) sh = content_h - 60.0;
        double sx = floor(ox + (content_w - sw) * 0.5);
        double sy = floor(oy + (content_h - sh) * 0.5);
        l->issue_sheet_card = (tr_rect_t){ sx, sy, sw, sh };
        double pad_s = 16.0;
        double btn_h = 32.0;
        double copy_w = 108.0;
        double close_w = 78.0;
        double btn_y = sy + sh - pad_s - btn_h;
        l->issue_sheet_copy_btn = (tr_rect_t){ sx + sw - pad_s - copy_w, btn_y, copy_w, btn_h };
        l->issue_sheet_close_btn = (tr_rect_t){ l->issue_sheet_copy_btn.x - 8.0 - close_w, btn_y, close_w, btn_h };
    }
    if (st) tr_panel_pairing_layout(st, l);
}

tr_rect_t tr_panel_peer_row_rect(const tr_layout_t *l, size_t idx, double scroll_y) {
    tr_rect_t r = {
        l->peers_card.x + 1.0,
        l->peers_card.y + (double)TR_PEERS_PAD_Y + (double)idx * (double)TR_PEER_ROW_H - scroll_y,
        l->peers_card.w - 2.0,
        (double)TR_PEER_ROW_H
    };
    return r;
}

tr_rect_t tr_panel_peer_action_btn_rect(const tr_rect_t *row) {
    double bw = (double)TR_PEER_ACTION_W;
    double bh = (double)TR_PEER_ACTION_H;
    /* Right-align action button inside the peer row */
    tr_rect_t r = {
        row->x + row->w - ((double)TR_CARD_PAD - 1.0) - bw,
        row->y + (row->h - bh) * 0.5,
        bw, bh
    };
    return r;
}

tr_rect_t tr_panel_peer_name_hit_rect(const tr_rect_t *row, const tr_rect_t *btn) {
    double x = row->x + 60.0;
    double w = btn->x - x - 12.0;
    if (w < 40.0) w = 40.0;
    tr_rect_t r = { x, row->y + 8.0, w, 22.0 };
    return r;
}

double tr_panel_max_peers_scroll(const tr_layout_t *l, size_t row_count) {
    double content_h = (double)row_count * (double)TR_PEER_ROW_H + 2.0 * (double)TR_PEERS_PAD_Y;
    double avail_h = l->peers_card.h;
    return (content_h > avail_h) ? (content_h - avail_h) : 0.0;
}

tr_hit_t tr_panel_hit_test(const tr_layout_t *l, const tr_panel_state_t *st,
                           double scroll_y, double x, double y) {
    tr_hit_t h = { TR_HIT_NONE, -1 };

    if (x < 0.0 || y < 0.0 || x > (double)l->width || y > (double)l->height) {
        return h;
    }

    if (st->issue_sheet_open) {
        if (rect_contains(l->issue_sheet_copy_btn, x, y)) { h.kind = TR_HIT_ISSUE_SHEET_COPY; return h; }
        if (rect_contains(l->issue_sheet_close_btn, x, y)) { h.kind = TR_HIT_ISSUE_SHEET_CLOSE; return h; }
        if (rect_contains(l->issue_sheet_card, x, y)) { h.kind = TR_HIT_ISSUE_SHEET_CARD; return h; }
        h.kind = TR_HIT_ISSUE_SHEET_BACKDROP;
        return h;
    }

    if (st->update_sheet_open) {
        if (rect_contains(l->update_sheet_now_btn, x, y)) { h.kind = TR_HIT_UPDATE_SHEET_NOW; return h; }
        if (rect_contains(l->update_sheet_later_btn, x, y)) { h.kind = TR_HIT_UPDATE_SHEET_LATER; return h; }
        if (rect_contains(l->update_sheet_card, x, y)) { h.kind = TR_HIT_UPDATE_SHEET_CARD; return h; }
        h.kind = TR_HIT_UPDATE_SHEET_BACKDROP;
        return h;
    }

    if (st->pair.sheet != TR_PANEL_SHEET_NONE) return tr_panel_pairing_hit(l, x, y);

    if (st->addr_dropdown_open && st->direct_addr_count > 1) {
        if (rect_contains(l->direct_addr_menu, x, y)) {
            int idx = (int)((y - l->direct_addr_menu.y - 4.0) / 30.0);
            if (idx >= 0 && (size_t)idx < st->direct_addr_count) {
                h.kind = TR_HIT_DIRECT_ADDR_ITEM;
                h.peer_index = idx;
                return h;
            }
        }
        if (rect_contains(l->direct_addr, x, y)) { h.kind = TR_HIT_DIRECT_ADDR; return h; }
        h.kind = TR_HIT_ADDR_DROPDOWN_BACKDROP;
        return h;
    }

    if (!st->server_decorations && l->close_btn.w > 0.0 && rect_contains(l->close_btn, x, y)) { h.kind = TR_HIT_CLOSE_BTN; return h; }
    if (l->host_toggle_btn.w > 0.0 && rect_contains(l->host_toggle_btn, x, y)) { h.kind = TR_HIT_HOST_TOGGLE; return h; }
    if (l->code_eye_btn.w > 0.0 && rect_contains(l->code_eye_btn, x, y)) { h.kind = TR_HIT_CODE_TOGGLE; return h; }
    if (l->code_pill.w > 0.0 && rect_contains(l->code_pill, x, y)) { h.kind = TR_HIT_CODE_COPY; return h; }
    if (!st->server_decorations && rect_contains(l->header, x, y)) { h.kind = TR_HIT_HEADER_DRAG; return h; }

    if (rect_contains(l->direct_toggle, x, y)) { h.kind = TR_HIT_DIRECT_TOGGLE; return h; }
    if (rect_contains(l->direct_port_pill, x, y)) { h.kind = TR_HIT_DIRECT_PORT; return h; }
    if (st->direct_enabled) {
        if (st->direct_addr_count > 1 && rect_contains(l->direct_addr, x, y)) { h.kind = TR_HIT_DIRECT_ADDR; return h; }
        if (rect_contains(l->direct_copy, x, y)) {
            bool dn_ready = (st->direct_url[0] != '\0' && st->direct_error[0] == '\0');
            h.kind = dn_ready ? TR_HIT_DIRECT_COPY : TR_HIT_ISSUE_INFO;
            return h;
        }
        if (rect_contains(l->direct_rotate, x, y)) { h.kind = TR_HIT_DIRECT_ROTATE; return h; }
        if (st->direct_qr_valid && rect_contains(l->direct_qr, x, y)) { h.kind = TR_HIT_DIRECT_QR; return h; }
    }

    if (rect_contains(l->footer_version, x, y)) {
        h.kind = (st->update_available && st->update_latest[0])
                     ? TR_HIT_FOOTER_UPDATE
                     : TR_HIT_FOOTER_VERSION;
        return h;
    }
    if (rect_contains(l->launch_login_hit, x, y)) {
        h.kind = TR_HIT_LAUNCH_LOGIN;
        return h;
    }

    if ((l->nearby_settings.w > 0.0 && rect_contains(l->nearby_settings, x, y)) ||
        (l->nearby_paired.w > 0.0 && rect_contains(l->nearby_paired, x, y))) {
        h.kind = TR_HIT_NEARBY_SETTINGS;
        return h;
    }
    if (rect_contains(l->peers_card, x, y) &&
        y >= l->peers_card.y + (double)TR_PEERS_PAD_Y &&
        y <= l->peers_card.y + l->peers_card.h - (double)TR_PEERS_PAD_Y) {
        size_t sess_n = st->connected_session_count;
        for (size_t s = 0; s < sess_n; ++s) {
            tr_rect_t row = tr_panel_peer_row_rect(l, s, scroll_y);
            if (rect_contains(row, x, y)) {
                tr_rect_t btn = tr_panel_peer_action_btn_rect(&row);
                if (rect_contains(btn, x, y)) {
                    h.kind = TR_HIT_SESSION_DISCONNECT;
                    h.peer_index = (int)s;
                }
                return h;
            }
        }
        for (size_t i = 0; i < st->nearby_count; ++i) {
            tr_rect_t row = tr_panel_peer_row_rect(l, sess_n + i, scroll_y);
            if (rect_contains(row, x, y)) return tr_panel_nearby_hit(st, i, &row, x, y);
        }
        for (size_t i = 0; i < st->peer_count; ++i) {
            tr_rect_t row = tr_panel_peer_row_rect(l, sess_n + st->nearby_count + i, scroll_y);
            if (rect_contains(row, x, y)) {
                bool has_action = st->peers[i].online || st->peers[i].can_wake;
                tr_rect_t btn = tr_panel_peer_action_btn_rect(&row);
                tr_rect_t name_r = tr_panel_peer_name_hit_rect(&row, &btn);
                if (!has_action) {
                    size_t nlen = strlen(st->peers[i].hostname);
                    double est_w = (double)nlen * 8.5 + 8.0;
                    if (est_w < 24.0) est_w = 24.0;
                    if (est_w < name_r.w) name_r.w = est_w;
                }
                h.peer_index = (int)i;
                if (has_action && rect_contains(btn, x, y)) {
                    h.kind = TR_HIT_PEER_ACTION;
                } else if (st->peers[i].url[0] && rect_contains(name_r, x, y)) {
                    h.kind = TR_HIT_PEER_NAME;
                } else {
                    h.kind = TR_HIT_PEER_ROW;
                }
                return h;
            }
        }
    }
    return h;
}
