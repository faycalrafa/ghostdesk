/* cap-exception: core module exceeding 500 lines */
#include "tr_panel_account.h"
#include "tr_panel_ghost.h"
#include "tr_panel_nearby.h"
#include "tr_panel_rows.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static bool is_tailnet_ipv4_str(const char *ip) {
    unsigned a = 0, b = 0, c = 0, d = 0;
    return ip && sscanf(ip, "%u.%u.%u.%u", &a, &b, &c, &d) == 4 && a == 100 && b >= 64 && b <= 127;
}

static void render_direct_addr_dropdown(const tr_gfx_t *g, cairo_t *cr, const tr_layout_t *l,
                                        const tr_palette_t *pal, const tr_panel_state_t *st,
                                        tr_hit_t hovered, const tr_text_style_t *f_mono,
                                        const tr_text_style_t *f_tag) {
    if (!st->addr_dropdown_open || st->direct_addr_count <= 1 || l->direct_addr_menu.w <= 0.0) return;
    tr_rect_t m = l->direct_addr_menu;
    tr_panel_fill_stroke_rounded_rect(g, cr, m.x, m.y, m.w, m.h, 8.0,
                                      tr_panel_rgba_make(0x1E / 255.0, 0x1E / 255.0, 0x21 / 255.0, 1.0),
                                      pal->border_strong, 1.0);
    for (size_t i = 0; i < st->direct_addr_count; ++i) {
        double iy = m.y + 4.0 + (double)i * 30.0;
        bool is_sel = (i == st->direct_addr_index);
        bool is_hot = (hovered.kind == TR_HIT_DIRECT_ADDR_ITEM && hovered.peer_index == (int)i);
        if (is_hot || is_sel) {
            tr_panel_fill_stroke_rounded_rect(g, cr, m.x + 4.0, iy + 1.0, m.w - 8.0, 28.0, 6.0,
                                              is_hot ? pal->hover : pal->accent_bg,
                                              tr_panel_rgba_make(0, 0, 0, 0), 0.0);
        }
        const char *ip = st->direct_addrs[i];
        const char *tag = is_tailnet_ipv4_str(ip) ? "VPN" : "LAN";
        tr_panel_draw_text_box(g, cr, is_sel ? "✓" : "", m.x + 10.0, iy, 16.0, 30.0, f_tag, pal->emerald);
        tr_panel_draw_text_box(g, cr, ip, m.x + 26.0, iy, m.w - 68.0, 30.0, f_mono,
                               is_sel ? pal->fg : pal->fg_secondary);
        tr_panel_draw_text_box(g, cr, tag, m.x + m.w - 40.0, iy, 30.0, 30.0, f_tag, pal->accent_icon);
    }
}

void tr_panel_render(const tr_gfx_t *g, cairo_t *cr, double scale_x, double scale_y,
                     tr_layout_t *l, const tr_palette_t *pal,
                     const tr_panel_state_t *st, double scroll_y,
                     tr_hit_t hovered, tr_hit_t pressed, int64_t now_ms) {
    const tr_text_style_t f_section = { "Inter, Sans", 12.0, TR_PANGO_WEIGHT_SEMIBOLD, TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END };
    const tr_text_style_t f_host    = { "Inter, Sans", 15.0, TR_PANGO_WEIGHT_SEMIBOLD, TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END };
    const tr_text_style_t f_hint    = { "Inter, Sans", 12.0, TR_PANGO_WEIGHT_NORMAL, TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END };
    const tr_text_style_t f_mono    = { "JetBrains Mono, Monospace", 11.5, TR_PANGO_WEIGHT_MEDIUM, TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_MIDDLE };
    const tr_text_style_t f_port    = { "JetBrains Mono, Monospace", 10.5, TR_PANGO_WEIGHT_MEDIUM, TR_PANGO_ALIGN_CENTER, TR_PANGO_ELLIPSIZE_END };
    const tr_text_style_t f_btn     = { "Inter, Sans", 12.5, TR_PANGO_WEIGHT_SEMIBOLD, TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END };
    const tr_text_style_t f_pill    = { "Inter, Sans", 11.5, TR_PANGO_WEIGHT_SEMIBOLD, TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END };
    const tr_text_style_t f_ver     = { "JetBrains Mono, Monospace", 11.0, TR_PANGO_WEIGHT_MEDIUM, TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END };
    const tr_text_style_t f_footer  = { "Inter, Sans", 12.0, TR_PANGO_WEIGHT_NORMAL, TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END };
    const tr_text_style_t f_title_c = { "Inter, Sans", 13.0, TR_PANGO_WEIGHT_SEMIBOLD, TR_PANGO_ALIGN_CENTER, TR_PANGO_ELLIPSIZE_END };

    g->save(cr);
    g->scale(cr, scale_x, scale_y);

    int shadow_pad = st ? st->shadow_pad : 0;
    if (shadow_pad > 0) {
        tr_panel_draw_window_shadow(g, cr, (double)shadow_pad, (double)shadow_pad,
                                    (double)l->width, (double)l->height,
                                    (double)TR_CARD_RADIUS, pal);
        g->translate(cr, (double)shadow_pad, (double)shadow_pad);
        g->save(cr);
        tr_panel_path_rounded_rect(g, cr, 0.0, 0.0, (double)l->width, (double)l->height,
                                   (double)TR_CARD_RADIUS);
        g->clip(cr);
    }

    /* 1. Window background */
    tr_panel_set_color(g, cr, pal->bg);
    g->rectangle(cr, 0, 0, (double)l->width, (double)l->height);
    g->fill(cr);

    /* 2. Header bar: Left status pill | Centered GhostDesk title | Right Start/Stop + close */
    bool dn_active = st->direct_enabled;
    bool online = dn_active || (st->url[0] != '\0' && st->network_error[0] == '\0');
    bool has_display = (st->host_running || st->display_count > 0);
    bool is_ready = st->host_running && online && has_display;
    int conn_count = (st->connected_session_count > 0) ? (int)st->connected_session_count : st->active_sessions;

    char status_txt[48];
    if (!st->host_running) {
        snprintf(status_txt, sizeof(status_txt), "Stopped");
    } else if (!online) {
        snprintf(status_txt, sizeof(status_txt), "Offline");
    } else if (!has_display) {
        snprintf(status_txt, sizeof(status_txt), "No Display");
    } else if (conn_count > 0) {
        snprintf(status_txt, sizeof(status_txt), "%d connected", conn_count);
    } else {
        snprintf(status_txt, sizeof(status_txt), "Ready");
    }

    double st_tw = 0.0, st_th = 0.0;
    tr_panel_measure_text(g, cr, status_txt, &f_pill, 120.0, &st_tw, &st_th);
    double max_pill_w = 136.0;
    double pill_w = st_tw + 28.0;
    if (pill_w < 68.0) pill_w = 68.0;
    if (pill_w > max_pill_w) pill_w = max_pill_w;
    double pill_h = 24.0;
    double pill_x = l->content_x + (double)TR_OUTER_MARGIN;
    double pill_y = l->content_y + 11.0;

    tr_rgba_t pill_bg = is_ready ? pal->emerald_bg : pal->warning_bg;
    tr_rgba_t pill_bd = is_ready ? pal->emerald_border : pal->warning_border;
    tr_rgba_t pill_fg = is_ready ? pal->emerald_fg : pal->warning;
    tr_rgba_t dot_col = is_ready ? pal->emerald : pal->warning;

    tr_panel_fill_stroke_rounded_rect(g, cr, pill_x, pill_y, pill_w, pill_h, pill_h * 0.5,
                                      pill_bg, pill_bd, 1.0);
    tr_panel_draw_circle_dot(g, cr, pill_x + 11.5, pill_y + pill_h * 0.5, 3.2, dot_col);
    tr_panel_draw_text_box(g, cr, status_txt, pill_x + 19.0, pill_y, pill_w - 24.0, pill_h,
                           &f_pill, pill_fg);

    /* Start / Stop Host Button (right-aligned before Close) */
    if (l->host_toggle_btn.w > 0.0) {
        bool ht_hot = (hovered.kind == TR_HIT_HOST_TOGGLE);
        bool ht_prs = (pressed.kind == TR_HIT_HOST_TOGGLE);
        tr_rgba_t hbg = st->host_running
            ? (ht_prs ? pal->press : ht_hot ? pal->hover : pal->seg_track)
            : (ht_prs ? pal->accent_press : ht_hot ? pal->accent_hover : pal->accent);
        tr_rgba_t hbd = st->host_running
            ? (ht_hot ? pal->destructive : pal->border)
            : pal->accent;
        tr_rgba_t hfg = st->host_running
            ? (ht_hot ? pal->destructive : pal->fg_secondary)
            : pal->accent_fg;
        tr_panel_fill_stroke_rounded_rect(g, cr, l->host_toggle_btn.x, l->host_toggle_btn.y,
                                          l->host_toggle_btn.w, l->host_toggle_btn.h, 6.0,
                                          hbg, hbd, 1.0);
        tr_text_style_t f_ht = f_pill;
        f_ht.align = TR_PANGO_ALIGN_CENTER;
        tr_panel_draw_text_box(g, cr, st->host_running ? "Stop" : "Start",
                               l->host_toggle_btn.x, l->host_toggle_btn.y,
                               l->host_toggle_btn.w, l->host_toggle_btn.h, &f_ht, hfg);
    }

    /* Centered brand title (Tailscale tab removed — single unified Share card) */
    tr_panel_draw_text_box(g, cr, "GhostDesk", l->content_x + (l->content_w - 140.0) * 0.5,
                           l->content_y + 10.0, 140.0, 26.0, &f_title_c, pal->fg);

    /* Header right: Close button */
    if (!st->server_decorations && l->close_btn.w > 0.0) {
        bool close_hot = (hovered.kind == TR_HIT_CLOSE_BTN);
        bool close_prs = (pressed.kind == TR_HIT_CLOSE_BTN);
        if (close_hot || close_prs) {
            tr_panel_fill_stroke_rounded_rect(g, cr, l->close_btn.x, l->close_btn.y,
                                              l->close_btn.w, l->close_btn.h, 13.0,
                                              close_prs ? pal->press : pal->hover,
                                              tr_panel_rgba_make(0, 0, 0, 0), 0.0);
        }
        tr_panel_draw_icon_close(g, cr, l->close_btn.x + l->close_btn.w * 0.5,
                                 l->close_btn.y + l->close_btn.h * 0.5,
                                 (close_hot || close_prs) ? pal->fg : pal->fg_muted);
    }

    /* 3. Share section header */
    tr_panel_draw_text_box(g, cr, "Share This Device", l->content_x + (double)TR_OUTER_MARGIN + 2.0, l->share_title_y,
                           220.0, 20.0, &f_section, pal->fg_secondary);

    /* 4. Unified Share Card (Direct Network / LAN / VPN) */
    tr_panel_draw_card(g, cr, l->share_card, pal);
    {
        /* Direct Network (LAN / VPN) Share Card */
        double badge_x = l->share_card.x + (double)TR_CARD_PAD;
        double badge_y = l->share_card.y + (double)TR_CARD_PAD;
        tr_panel_fill_stroke_rounded_rect(g, cr, badge_x, badge_y, 40.0, 40.0, 10.0,
                                          st->direct_enabled ? pal->accent_bg : tr_panel_rgba_with_alpha(pal->fg, 0.06),
                                          tr_panel_rgba_make(0, 0, 0, 0), 0.0);
        tr_panel_draw_icon_network(g, cr, badge_x + 20.0, badge_y + 20.0,
                                   st->direct_enabled ? pal->accent_icon : pal->fg_muted);

        double text_x = badge_x + 52.0;
        double title_tw = 0.0, title_th = 0.0;
        tr_panel_measure_text(g, cr, "Direct Network", &f_host, 180.0, &title_tw, &title_th);
        tr_panel_draw_text_box(g, cr, "Direct Network", text_x, l->share_card.y + 15.0,
                               title_tw + 4.0, 22.0, &f_host, pal->fg);

        {
            char port_txt[20];
            if (st->port_editing) {
                snprintf(port_txt, sizeof(port_txt), ":%s|", st->port_buf);
            } else {
                snprintf(port_txt, sizeof(port_txt), ":%u",
                         (unsigned)(st->direct_port ? st->direct_port : TR_DIRECT_DEFAULT_PORT));
            }
            double ptw = 0.0, pth = 0.0;
            tr_panel_measure_text(g, cr, port_txt, &f_port, 72.0, &ptw, &pth);
            double pw = ptw + 14.0;
            if (st->port_editing && pw < 62.0) pw = 62.0;
            double px = text_x + title_tw + 8.0;
            double py = l->share_card.y + 16.0;
            double max_pw = l->direct_toggle.x - px - 8.0;
            if (max_pw > 36.0 && pw > max_pw) pw = max_pw;
            l->direct_port_pill = (tr_rect_t){ px, py, pw, 20.0 };

            bool port_hot = (hovered.kind == TR_HIT_DIRECT_PORT);
            tr_rgba_t pbg = st->port_editing ? pal->bg
                          : port_hot         ? pal->hover
                                             : pal->seg_track;
            tr_rgba_t pbd = st->port_editing ? (st->port_err ? pal->warning : pal->accent)
                          : port_hot         ? pal->border_strong
                                             : pal->border;
            tr_rgba_t pfg = st->port_editing ? pal->fg
                          : port_hot         ? pal->fg
                                             : pal->fg_secondary;
            tr_panel_fill_stroke_rounded_rect(g, cr, px, py, pw, 20.0, 10.0,
                                              pbg, pbd, st->port_editing ? 1.5 : 1.0);
            tr_panel_draw_text_box(g, cr, port_txt, px, py, pw, 20.0, &f_port, pfg);
        }

        const char *dsub = st->direct_error[0] ? "Direct Network needs attention"
            : st->direct_enabled
            ? "Accessible on your local network or VPN"
            : "Share over LAN or VPN without Tailscale";
        double sub_w = l->direct_toggle.x - text_x - 12.0;
        tr_panel_draw_text_box(g, cr, dsub, text_x, l->share_card.y + 37.0,
                               sub_w, 18.0, &f_hint, st->direct_error[0] ? pal->warning : pal->fg_secondary);

        tr_panel_draw_toggle_switch(g, cr, l->direct_toggle, st->direct_enabled,
                                    hovered.kind == TR_HIT_DIRECT_TOGGLE, pal);

        if (st->direct_enabled) {
            /* Crisp 1px hairline divider */
            tr_panel_draw_hline(g, cr, l->share_card.x + (double)TR_CARD_PAD,
                                l->share_card.x + l->share_card.w - (double)TR_CARD_PAD,
                                l->share_card.y + 66.5, pal->divider);

            /* Interface selector pill */
            if (st->direct_addr_count > 0) {
                bool addr_hot = (st->direct_addr_count > 1 && hovered.kind == TR_HIT_DIRECT_ADDR);
                tr_panel_fill_stroke_rounded_rect(g, cr, l->direct_addr.x, l->direct_addr.y,
                                                  l->direct_addr.w, l->direct_addr.h, 8.0,
                                                  addr_hot ? pal->hover : tr_panel_rgba_with_alpha(pal->fg, 0.05),
                                                  addr_hot ? pal->border_strong : pal->border, 1.0);
                const char *ip = st->direct_addrs[st->direct_addr_index];
                tr_panel_draw_text_box(g, cr, ip, l->direct_addr.x + 10.0, l->direct_addr.y,
                                       l->direct_addr.w - 28.0, l->direct_addr.h, &f_mono, pal->fg);
                if (st->direct_addr_count > 1) {
                    tr_panel_draw_icon_chevron_down(g, cr, l->direct_addr.x + l->direct_addr.w - 13.0,
                                                    l->direct_addr.y + l->direct_addr.h * 0.5, pal->fg_secondary);
                }
            } else {
                tr_panel_draw_text_box(g, cr, "No active network connection",
                                       l->direct_addr.x, l->direct_addr.y,
                                       l->direct_addr.w, l->direct_addr.h, &f_hint, pal->fg_muted);
            }

            /* Direct Copy Link button (or Issue Info when Direct Network has an error / no URL) */
            bool has_durl = (st->direct_url[0] != '\0' && st->direct_error[0] == '\0');
            tr_hit_kind_t dhit = has_durl ? TR_HIT_DIRECT_COPY : TR_HIT_ISSUE_INFO;
            tr_panel_draw_share_action_btn(g, cr, l->direct_copy, &f_btn, pal, has_durl,
                                           has_durl && (now_ms < st->direct_copied_until_ms),
                                           st->has_ai_cli, hovered.kind == dhit, pressed.kind == dhit);

            /* Rotate Token icon button */
            bool rot_hot = (hovered.kind == TR_HIT_DIRECT_ROTATE);
            bool rot_prs = (pressed.kind == TR_HIT_DIRECT_ROTATE);
            tr_panel_fill_stroke_rounded_rect(g, cr, l->direct_rotate.x, l->direct_rotate.y,
                                              l->direct_rotate.w, l->direct_rotate.h, 8.0,
                                              rot_prs ? pal->press : rot_hot ? pal->hover : tr_panel_rgba_with_alpha(pal->fg, 0.05),
                                              rot_hot ? pal->border_strong : pal->border, 1.0);
            tr_panel_draw_icon_refresh(g, cr, l->direct_rotate.x + l->direct_rotate.w * 0.5,
                                       l->direct_rotate.y + l->direct_rotate.h * 0.5,
                                       rot_hot ? pal->fg : pal->fg_secondary);

            /* Direct QR Code Badge */
            if (st->direct_qr_valid) {
                tr_panel_draw_qr_badge(g, cr, l->direct_qr, st->direct_qr_buf, st->direct_qr_valid,
                                       hovered.kind == TR_HIT_DIRECT_QR, pal);
            }

            /* Session Code pill (masked until revealed) + View/Hide toggle beside Rotate */
            if (st->direct_token[0]) {
                char code_txt[80];
                if (st->token_revealed) {
                    snprintf(code_txt, sizeof(code_txt), "CODE %s", st->direct_token);
                } else {
                    snprintf(code_txt, sizeof(code_txt), "••••••");
                }
                const char *eye_lbl = st->token_revealed ? "Hide" : "View";
                double ctw = 0.0, cth = 0.0;
                double eye_w = 38.0;
                double avail = l->direct_qr.x - (l->direct_rotate.x + l->direct_rotate.w + 8.0) - 8.0;
                double max_cw = avail - eye_w - 4.0;
                if (max_cw >= 46.0) {
                    tr_panel_measure_text(g, cr, code_txt, &f_port, max_cw - 8.0, &ctw, &cth);
                    double cw = ctw + 10.0;
                    if (cw > max_cw) cw = max_cw;
                    double ch = 24.0;
                    double cx = l->direct_rotate.x + l->direct_rotate.w + 8.0;
                    double cy = l->direct_copy.y + (l->direct_copy.h - ch) * 0.5;
                    l->code_pill = (tr_rect_t){ cx, cy, cw, ch };
                    l->code_eye_btn = (tr_rect_t){ cx + cw + 4.0, cy, eye_w, ch };
                    bool cp_hot = (hovered.kind == TR_HIT_CODE_COPY);
                    bool eye_hot = (hovered.kind == TR_HIT_CODE_TOGGLE);
                    tr_panel_fill_stroke_rounded_rect(g, cr, cx, cy, cw, ch, 6.0,
                                                      cp_hot ? pal->hover : pal->accent_bg,
                                                      cp_hot ? pal->border_strong : pal->border, 1.0);
                    tr_panel_draw_text_box(g, cr, code_txt, cx, cy, cw, ch, &f_port, pal->accent_icon);
                    tr_panel_fill_stroke_rounded_rect(g, cr, l->code_eye_btn.x, cy, eye_w, ch, 6.0,
                                                      eye_hot ? pal->hover : pal->seg_track,
                                                      eye_hot ? pal->border_strong : pal->border, 1.0);
                    tr_text_style_t f_eye = f_port;
                    f_eye.align = TR_PANGO_ALIGN_CENTER;
                    tr_panel_draw_text_box(g, cr, eye_lbl, l->code_eye_btn.x, cy, eye_w, ch,
                                           &f_eye, eye_hot ? pal->fg : pal->fg_secondary);
                }
            }
        }
    }

    /* 5. Connected Devices section header */
    {
        tr_panel_draw_text_box(g, cr, "Devices", l->content_x + (double)TR_OUTER_MARGIN + 2.0, l->peers_title_y,
                               240.0, 20.0, &f_section, pal->fg_secondary);
        tr_panel_account_draw_links(g, cr, l, pal, st, hovered);
    }

    /* 6. Connected Devices & Peers Card */
    tr_panel_draw_card(g, cr, l->peers_card, pal);

    g->save(cr);
    tr_panel_path_rounded_rect(g, cr, l->peers_card.x + 1.0, l->peers_card.y + (double)TR_PEERS_PAD_Y,
                               l->peers_card.w - 2.0, l->peers_card.h - 2.0 * (double)TR_PEERS_PAD_Y,
                               (double)TR_CARD_RADIUS - 3.0);
    g->clip(cr);

    if (tr_panel_row_count(st) == 0) {
        tr_text_style_t f_empty = f_hint;
        f_empty.align = TR_PANGO_ALIGN_CENTER;
        /* The ghost (with 12 px for its arcs) and the text centred as one group; a short card shrinks it */
        double text_y = l->peers_card.y + l->peers_card.h * 0.5 - 12.0;
        double ghost = fmin(72.0, l->peers_card.h - 56.0);
        tr_panel_ghost_mood_t busy_mood;
        if (ghost >= 32.0 && !tr_panel_ghost_update_mood(st, &busy_mood)) {
            double top = l->peers_card.y + (l->peers_card.h - ghost - 44.0) * 0.5 + 12.0;
            tr_panel_draw_ghost(g, cr, st->peers_scanning ? TR_PANEL_GHOST_SEARCHING : TR_PANEL_GHOST_OFFLINE,
                                l->peers_card.x + l->peers_card.w * 0.5, top + ghost * 0.5, ghost,
                                tr_panel_ghost_time(now_ms));
            text_y = top + ghost + 8.0;
        }
        tr_panel_draw_text_box(g, cr,
                               st->peers_scanning ? "Scanning devices..." : "No devices connected",
                               l->peers_card.x + 16.0, text_y,
                               l->peers_card.w - 32.0, 24.0, &f_empty, pal->fg_muted);
    } else {
        tr_panel_rows_draw(g, cr, l, pal, st, scroll_y, hovered, pressed, now_ms);
        /* Subtle overlay scroll indicator if list overflows */
        double max_sc = tr_panel_max_peers_scroll(l, st);
        if (max_sc > 0.5) {
            double total_h = tr_panel_rows_height(st);
            double thumb_h = (l->peers_card.h / total_h) * (l->peers_card.h - 12.0);
            if (thumb_h < 24.0) thumb_h = 24.0;
            double frac = scroll_y / max_sc;
            double thumb_y = l->peers_card.y + 6.0 + frac * (l->peers_card.h - 12.0 - thumb_h);
            tr_panel_path_rounded_rect(g, cr, l->peers_card.x + l->peers_card.w - 5.5, thumb_y, 3.5, thumb_h, 1.75);
            tr_panel_set_color(g, cr, tr_panel_rgba_with_alpha(pal->fg, 0.24));
            g->fill(cr);
        }
    }
    g->restore(cr);

    /* 7. Refined Subtle Footer Bar: Left muted version | Right Launch at Login */
    tr_panel_draw_hline(g, cr, l->content_x + (double)TR_OUTER_MARGIN,
                        l->content_x + l->content_w - (double)TR_OUTER_MARGIN,
                        l->footer.y + 0.5, tr_panel_rgba_with_alpha(pal->fg, pal->is_light ? 0.08 : 0.06));

    {
        bool login_hot = (hovered.kind == TR_HIT_LAUNCH_LOGIN);
        double login_tw = 0.0, login_th = 0.0;
        tr_panel_measure_text(g, cr, "Launch at Login", &f_footer, 200.0, &login_tw, &login_th);
        double right_edge = l->content_x + l->content_w - (double)TR_OUTER_MARGIN;
        double label_x = right_edge - login_tw;
        l->launch_login_box.x = floor(label_x - 8.0 - l->launch_login_box.w);
        l->launch_login_hit.x = l->launch_login_box.x;
        l->launch_login_hit.w = right_edge - l->launch_login_hit.x;
        tr_panel_draw_checkbox(g, cr, l->launch_login_box, st->launch_at_login, login_hot, pal);
        tr_panel_draw_text_box(g, cr, "Launch at Login",
                               label_x, l->footer.y,
                               login_tw + 2.0, l->footer.h,
                               &f_footer, login_hot ? pal->fg : pal->fg_secondary);

        if (st->update_available && st->update_latest[0]) {
            bool upd_hot = (hovered.kind == TR_HIT_FOOTER_UPDATE);
            bool upd_prs = (pressed.kind == TR_HIT_FOOTER_UPDATE);
            char ulabel[72];
            if (strcmp(st->update_state, "downloading") == 0 ||
                strcmp(st->update_state, "verifying") == 0 ||
                strcmp(st->update_state, "installing") == 0) {
                snprintf(ulabel, sizeof(ulabel), "Updating…");
            } else if (strcmp(st->update_state, "ready") == 0) {
                snprintf(ulabel, sizeof(ulabel), "Restarting…");
            } else {
                snprintf(ulabel, sizeof(ulabel), "v%s", st->update_latest);
            }
            double utw = 0.0, uth = 0.0;
            double max_uw = l->launch_login_box.x - (l->content_x + (double)TR_OUTER_MARGIN) - 12.0;
            if (max_uw < 64.0) max_uw = 64.0;
            tr_panel_measure_text(g, cr, ulabel, &f_pill, max_uw - 30.0, &utw, &uth);
            double up_w = utw + 30.0;
            if (up_w > max_uw) up_w = max_uw;
            double up_h = 24.0;
            double up_x = l->content_x + (double)TR_OUTER_MARGIN;
            double up_y = l->footer.y + ((double)TR_FOOTER_H - up_h) * 0.5;
            l->footer_version = (tr_rect_t){ up_x, up_y, up_w, up_h };

            double bg_a = upd_prs ? (pal->is_light ? 0.20 : 0.26)
                        : upd_hot ? (pal->is_light ? 0.14 : 0.20)
                                  : (pal->is_light ? 0.08 : 0.12);
            double bd_a = upd_hot || upd_prs ? 0.44 : 0.24;
            tr_panel_fill_stroke_rounded_rect(g, cr, up_x, up_y, up_w, up_h, up_h * 0.5,
                                              tr_panel_rgba_with_alpha(pal->accent, bg_a),
                                              tr_panel_rgba_with_alpha(pal->accent, bd_a), 1.0);
            tr_rgba_t badge_col = upd_prs ? pal->accent_press
                                : upd_hot ? pal->accent_hover
                                          : pal->accent;
            tr_panel_draw_icon_update_arrow(g, cr, up_x + 11.5, up_y + up_h * 0.5, 7.0,
                                            badge_col, pal->accent_fg);
            tr_panel_draw_text_box(g, cr, ulabel, up_x + 22.0, up_y, up_w - 28.0, up_h,
                                   &f_pill, pal->fg);
        } else {
            bool ver_hot = (hovered.kind == TR_HIT_FOOTER_VERSION);
            bool ver_prs = (pressed.kind == TR_HIT_FOOTER_VERSION);
            if (ver_hot || ver_prs) {
                tr_panel_fill_stroke_rounded_rect(g, cr, l->footer_version.x, l->footer_version.y,
                                                  l->footer_version.w, l->footer_version.h, 6.0,
                                                  ver_prs ? pal->press : pal->hover,
                                                  tr_panel_rgba_make(0, 0, 0, 0), 0.0);
            }
            char ver_str[96];
            snprintf(ver_str, sizeof(ver_str), "GhostDesk v%s · Faycal Rafa", st->version[0] ? st->version : GHOSTDESK_VERSION);
            tr_panel_draw_text_box(g, cr, ver_str, l->content_x + (double)TR_OUTER_MARGIN, l->footer_version.y,
                                   l->footer_version.w + 140.0, l->footer_version.h,
                                   &f_ver, ver_hot ? pal->accent_icon : pal->fg_muted);
        }
    }

    /* 8. Floating IP dropdown menu (above cards) */
    render_direct_addr_dropdown(g, cr, l, pal, st, hovered, &f_mono, &f_port);

    /* 9. Subtle toast overlay if active */
    if (st->toast_text[0] && now_ms < st->toast_until_ms) {
        tr_panel_draw_toast(g, cr, l, pal, st->toast_text);
    }

    /* 10. In-panel modals */
    tr_panel_account_draw(g, cr, l, pal, st, hovered, pressed);
    if (st->update_sheet_open) {
        tr_panel_draw_update_sheet(g, cr, l, pal, st, hovered, pressed);
    }
    if (st->issue_sheet_open) {
        tr_panel_draw_issue_sheet(g, cr, l, pal, st, hovered, pressed);
    }

    if (shadow_pad > 0) {
        g->restore(cr);
        tr_rgba_t frame_col = pal->is_light
                                  ? tr_panel_rgba_with_alpha(pal->fg, 0.13)
                                  : tr_panel_rgba_make(1.0, 1.0, 1.0, 0.12);
        tr_panel_path_rounded_rect(g, cr, 0.5, 0.5, (double)l->width - 1.0, (double)l->height - 1.0,
                                   (double)TR_CARD_RADIUS - 0.5);
        tr_panel_set_color(g, cr, frame_col);
        g->set_line_width(cr, 1.0);
        g->stroke(cr);
        if (!pal->is_light) {
            tr_panel_draw_top_specular(g, cr, 0.0, 0.0, (double)l->width, (double)l->height,
                                       (double)TR_CARD_RADIUS, tr_panel_rgba_make(1.0, 1.0, 1.0, 0.08));
        }
    } else {
        /* Crisp 1px outer frame hairline */
        tr_panel_set_color(g, cr, tr_panel_rgba_with_alpha(pal->fg, pal->is_light ? 0.14 : 0.12));
        g->set_line_width(cr, 1.0);
        g->rectangle(cr, 0.5, 0.5, (double)l->width - 1.0, (double)l->height - 1.0);
        g->stroke(cr);
    }

    g->restore(cr);
}
