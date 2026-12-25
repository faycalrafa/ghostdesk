#include "tr_panel_pairing.h"
#include "nearby/tr_nearby_text.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define PAD 18.0
#define BTN_H 32.0
#define ROW_H 44.0
#define LIST_Y 212.0 /* in the settings */

#define STYLE(name, size, weight, align)                                                      \
    static const tr_text_style_t name = {"Inter, Sans", size, TR_PANGO_WEIGHT_##weight,       \
                                         TR_PANGO_ALIGN_##align, TR_PANGO_ELLIPSIZE_END}
STYLE(k_title, 14.5, SEMIBOLD, LEFT);
STYLE(k_text, 12.0, NORMAL, LEFT);
STYLE(k_center, 12.0, NORMAL, CENTER);
STYLE(k_label, 12.0, SEMIBOLD, LEFT);
STYLE(k_name, 12.5, SEMIBOLD, LEFT);
STYLE(k_sub, 11.0, NORMAL, LEFT);
STYLE(k_button, 12.0, SEMIBOLD, CENTER);
STYLE(k_choice, 11.0, SEMIBOLD, CENTER);
STYLE(k_link, 11.5, NORMAL, RIGHT);
STYLE(k_number, 32.0, SEMIBOLD, CENTER);
static const tr_text_style_t k_command = {"JetBrains Mono, Monospace", 11.0, TR_PANGO_WEIGHT_NORMAL,
                                          TR_PANGO_ALIGN_LEFT, TR_PANGO_ELLIPSIZE_END};

static bool inside(tr_rect_t r, double x, double y) {
    return x >= r.x && x <= r.x + r.w && y >= r.y && y <= r.y + r.h;
}

static bool is_state(const tr_panel_state_t *st, const char *state) {
    return strcmp(st->pair.with.state, state) == 0;
}

/* ---- layout ---- */

static void add(tr_layout_t *l, int id, const char *label, int style, double x, double y, double w, double h) {
    if (l->pairing_btn_count == sizeof(l->pairing_btns) / sizeof(l->pairing_btns[0])) return;
    l->pairing_btns[l->pairing_btn_count++] = (tr_sheet_btn_t){{x, y, w, h}, label, id, style};
}

static tr_rect_t place_card(tr_layout_t *l, double w, double h) {
    l->pairing_card = (tr_rect_t){floor(l->content_x + (l->content_w - w) * 0.5),
                                  floor(l->content_y + (l->content_h - h) * 0.5), w, h};
    return l->pairing_card;
}

/* The button that leaves and, unless `label` is NULL, the one that goes on. */
static void add_answers(tr_layout_t *l, const char *leave, int id, const char *label) {
    tr_rect_t c = l->pairing_card;
    double right = c.x + c.w - PAD, y = c.y + c.h - PAD - BTN_H;
    if (label) {
        add(l, id, label, TR_SHEET_BTN_PRIMARY, right - 108.0, y, 108.0, BTN_H);
        right -= 118.0;
    }
    add(l, TR_PAIR_BTN_CLOSE, leave, TR_SHEET_BTN_PLAIN, right - 80.0, y, 80.0, BTN_H);
}

/* Not where the other device has no passkey or cannot pair at all. */
static bool offers_passkey(const tr_panel_state_t *st) {
    return !st->pair.with.incoming && !is_state(st, "paired") && !is_state(st, "confirmed") &&
           !(st->pair.by_passkey && is_state(st, "connecting")) && strcmp(st->pair.with.reason, "nopasskey") != 0 &&
           strcmp(st->pair.with.reason, "version") != 0;
}

static void layout_pair(const tr_panel_state_t *st, tr_layout_t *l, double w) {
    bool passkey = offers_passkey(st);
    tr_rect_t c = place_card(l, w, passkey ? 280.0 : 240.0);
    if (passkey) {
        add(l, TR_PAIR_BTN_USE_PASSKEY, "Use their passkey", TR_SHEET_BTN_PLAIN, c.x + PAD,
            c.y + c.h - PAD - 2.0 * BTN_H - 10.0, c.w - 2.0 * PAD, BTN_H);
    }
    add_answers(l, is_state(st, "paired") ? "Done" : is_state(st, "failed") ? "Close" : "Cancel", TR_PAIR_BTN_MATCH,
                is_state(st, "compare") ? "They match" : NULL);
    if (!tr_panel_pairing_unasked(&st->pair.with)) return;
    double x = c.x + PAD, y = c.y + c.h - PAD - BTN_H;
    bool asked = st->pair.removing[0] != '\0';
    add(l, asked ? TR_PAIR_BTN_KEEP : TR_PAIR_BTN_UNPAIR, asked ? "Keep" : "Remove", TR_SHEET_BTN_PLAIN, x, y,
        80.0, BTN_H);
    if (asked) add(l, TR_PAIR_BTN_CONFIRM, "Remove", TR_SHEET_BTN_PLAIN, x + 90.0, y, 80.0, BTN_H);
}

/* Keep is where Remove was, so that clicking twice removes nothing. */
static void add_removal(tr_layout_t *l, bool asked, int id, double right, double y) {
    add(l, asked ? TR_PAIR_BTN_KEEP : id, asked ? "Keep" : "Remove", TR_SHEET_BTN_PLAIN, right - 66.0, y, 66.0, 28.0);
    if (asked) add(l, TR_PAIR_BTN_CONFIRM, "Remove", TR_SHEET_BTN_PLAIN, right - 140.0, y, 66.0, 28.0);
}

static void layout_settings(const tr_panel_state_t *st, tr_layout_t *l) {
    double w = l->content_w - 32.0 > 400.0 ? 400.0 : l->content_w - 32.0;
    double tail = 12.0 + BTN_H + PAD, room = l->content_h - 32.0 - LIST_Y - tail;
    size_t rows = st->nearby_paired_count, fit = room < ROW_H ? 1 : (size_t)(room / ROW_H);
    if (rows > fit) rows = fit;
    l->pairing_rows = rows;
    tr_rect_t c = place_card(l, w, LIST_Y + (rows ? (double)rows * ROW_H : 24.0) + tail);
    double x = c.x + PAD, right = c.x + c.w - PAD;

    static const struct {
        const char *label;
        double part;
    } who[] = {{"Everyone nearby", 0.36}, {"Paired devices only", 0.42}, {"Nobody", 0.22}};
    double at = x;
    for (int i = 0; i < 3; ++i) {
        double part = (right - x) * who[i].part;
        add(l, TR_PAIR_BTN_WHO + i, who[i].label, (int)st->nearby_who == i ? TR_SHEET_BTN_CHOSEN : TR_SHEET_BTN_CHOICE,
            at + 2.0, c.y + 78.0, part - 4.0, 24.0);
        at += part;
    }

    bool asked = strcmp(st->pair.removing, TR_PAIR_PASSKEY_ITEM) == 0;
    double y = c.y + 143.0;
    if (asked || st->nearby_passkey) {
        add_removal(l, asked, TR_PAIR_BTN_PASSKEY_REMOVE, right, y);
        if (!asked) add(l, TR_PAIR_BTN_PASSKEY_SET, "Change", TR_SHEET_BTN_PLAIN, right - 140.0, y, 66.0, 28.0);
    } else {
        add(l, TR_PAIR_BTN_PASSKEY_SET, "Set a passkey", TR_SHEET_BTN_PLAIN, right - 108.0, y, 108.0, 28.0);
    }
    for (size_t i = st->pair.top; i < st->pair.top + rows && i < st->nearby_paired_count; ++i) {
        add_removal(l, strcmp(st->pair.removing, st->nearby_paired[i].id) == 0, TR_PAIR_BTN_ROW + (int)i, right,
                    c.y + LIST_Y + (double)(i - st->pair.top) * ROW_H + 8.0);
    }
    add_answers(l, "Close", 0, NULL);
}

void tr_panel_pairing_layout(const tr_panel_state_t *st, tr_layout_t *l) {
    double w = l->content_w - 40.0 > 360.0 ? 360.0 : l->content_w - 40.0;
    bool own = st->pair.sheet == TR_PANEL_SHEET_OWN_PASSKEY;
    switch (st->pair.sheet) {
    case TR_PANEL_SHEET_NONE:
        break;
    case TR_PANEL_SHEET_SETTINGS:
        layout_settings(st, l);
        break;
    case TR_PANEL_SHEET_PAIR:
        layout_pair(st, l, w);
        break;
    case TR_PANEL_SHEET_PEER_PASSKEY:
    case TR_PANEL_SHEET_OWN_PASSKEY:
        (void)place_card(l, w, 240.0);
        add_answers(l, st->pair.can_type ? "Cancel" : "Close", TR_PAIR_BTN_SUBMIT,
                    !st->pair.can_type ? NULL : !own ? "Pair" : st->pair.again ? "Set passkey" : "Next");
        break;
    }
}

tr_hit_t tr_panel_pairing_hit(const tr_layout_t *l, double x, double y) {
    for (size_t i = 0; i < l->pairing_btn_count; ++i) {
        if (inside(l->pairing_btns[i].r, x, y)) return (tr_hit_t){TR_HIT_PAIRING_BUTTON, l->pairing_btns[i].id};
    }
    return (tr_hit_t){TR_HIT_PAIRING_SHEET, -1};
}

/* ---- drawing ---- */

/* Breaks at spaces; the last of `max` lines is shortened when there is more. */
static void draw_lines(const tr_gfx_t *g, cairo_t *cr, const char *text, double x, double y, double w, double line_h,
                       int max, const tr_text_style_t *style, tr_rgba_t col) {
    char line[384];
    for (int i = 0; i < max && text[0]; ++i, y += line_h) {
        double need, h;
        snprintf(line, sizeof(line), "%s", text);
        tr_panel_measure_text(g, cr, line, style, 0.0, &need, &h);
        for (size_t n = strlen(line); i + 1 < max && need > w - 2.0 && n-- > 1;) {
            if (line[n] != ' ') continue;
            line[n] = '\0';
            tr_panel_measure_text(g, cr, line, style, 0.0, &need, &h);
        }
        tr_panel_draw_text_box(g, cr, line, x, y, w, line_h, style, col);
        text += strlen(line);
        while (*text == ' ') text++;
    }
}

/* What the other device cannot choose comes first. */
static void draw_peer(const tr_gfx_t *g, cairo_t *cr, const tr_panel_state_t *st, double x, double y, double w,
                      const tr_palette_t *pal) {
    char line[64], name[TR_NEARBY_DISPLAY_CAP];
    snprintf(line, sizeof(line), "Code %s", st->pair.with.code);
    tr_nearby_quoted_name(st->pair.with.name, name, sizeof(name));
    tr_panel_draw_text_box(g, cr, line, x, y, w, 17.0, &k_text, pal->fg);
    tr_panel_draw_text_box(g, cr, name, x, y + 18.0, w, 17.0, &k_text, pal->fg_secondary);
}

static void draw_pair(const tr_gfx_t *g, cairo_t *cr, tr_rect_t c, const tr_palette_t *pal, const tr_panel_state_t *st) {
    double x = c.x + PAD, w = c.w - 2.0 * PAD;
    bool confirmed = is_state(st, "confirmed"), failed = st->pair.error[0] != '\0';
    draw_peer(g, cr, st, x, c.y + 54.0, w, pal);
    if (is_state(st, "compare") || confirmed) {
        const char *text = failed      ? st->pair.error
                           : confirmed ? "Waiting for the other device to confirm…"
                                       : "Does the other device show this number?";
        tr_panel_draw_text_box(g, cr, st->pair.with.number, x, c.y + 98.0, w, 44.0, &k_number, pal->fg);
        draw_lines(g, cr, text, x, c.y + 146.0, w, 16.0, 2, &k_center, failed ? pal->destructive : pal->fg_secondary);
        return;
    }
    if (st->pair.removing[0]) {
        const char *ask = st->nearby_passkey ? "Remove this device? " TR_NEARBY_REMOVED_HINT : "Remove this device?";
        draw_lines(g, cr, ask, x, c.y + 108.0, w, 18.0, 3, &k_text, pal->fg);
        return;
    }
    const char *text = is_state(st, "paired")   ? "Files between the two devices now start without asking."
                       : is_state(st, "failed") ? tr_nearby_pair_failure_text(st->pair.with.reason)
                       : st->pair.by_passkey    ? "Checking the passkey…"
                                                : "Connecting to the other device…";
    draw_lines(g, cr, text, x, c.y + 108.0, w, 18.0, 3, &k_text, pal->fg);
}

/* The panel cannot read what is typed, but a terminal can. */
static void draw_command(const tr_gfx_t *g, cairo_t *cr, const char *command, int lines, double x, double y, double w,
                         const tr_palette_t *pal) {
    draw_lines(g, cr, "The panel cannot read your keyboard layout. Type this in a terminal instead:", x, y, w, 17.0, 2,
               &k_text, pal->fg_secondary);
    tr_panel_fill_stroke_rounded_rect(g, cr, x, y + 40.0, w, 12.0 + 16.0 * lines, 8.0, pal->bg, pal->border_strong, 1.0);
    draw_lines(g, cr, command, x + 10.0, y + 46.0, w - 20.0, 16.0, lines, &k_command, pal->fg);
}

/* One dot per character; the last ones when there are too many. */
static void draw_field(const tr_gfx_t *g, cairo_t *cr, tr_rect_t r, size_t dots, const char *label,
                       const tr_palette_t *pal) {
    size_t fit = (size_t)((r.w - 30.0) / 9.0);
    if (dots > fit) dots = fit;
    tr_panel_fill_stroke_rounded_rect(g, cr, r.x, r.y, r.w, r.h, 8.0, pal->bg, pal->accent_icon, 1.0);
    for (size_t i = 0; i < dots; ++i) {
        tr_panel_draw_circle_dot(g, cr, r.x + 15.0 + 9.0 * (double)i, r.y + r.h * 0.5, 2.6, pal->fg);
    }
    if (!dots) tr_panel_draw_text_box(g, cr, label, r.x + 18.0, r.y, r.w - 30.0, r.h, &k_text, pal->fg_muted);
    tr_panel_fill_stroke_rounded_rect(g, cr, r.x + 12.0 + 9.0 * (double)dots, r.y + 9.0, 1.5, r.h - 18.0, 0.0, pal->fg,
                                      tr_panel_rgba_make(0, 0, 0, 0), 0.0);
}

static void draw_passkey(const tr_gfx_t *g, cairo_t *cr, tr_rect_t c, const tr_palette_t *pal,
                         const tr_panel_state_t *st) {
    bool own = st->pair.sheet == TR_PANEL_SHEET_OWN_PASSKEY, again = st->pair.again, failed = st->pair.error[0] != '\0';
    double x = c.x + PAD, w = c.w - 2.0 * PAD;
    if (!own) draw_peer(g, cr, st, x, c.y + 54.0, w, pal);
    if (!st->pair.can_type) {
        char command[96];
        snprintf(command, sizeof(command), "ghostdesk nearby pair %s --passkey", st->pair.with.code);
        draw_command(g, cr, own ? "ghostdesk nearby passkey set" : command, own ? 1 : 2, x, c.y + (own ? 54.0 : 96.0), w,
                     pal);
        return;
    }
    if (own) {
        draw_lines(g, cr, "Whoever types it on their device is paired with this computer at once.", x, c.y + 54.0, w, 18.0,
                   2, &k_text, pal->fg_secondary);
    }
    tr_rect_t field = {x, c.y + 102.0, w, 34.0};
    draw_field(g, cr, field, st->pair.typed, !own ? "Their passkey" : again ? "The same again" : "New passkey", pal);
    const char *hint = !own    ? "The one its owner has set on that device."
                       : again ? "Type the same passkey once more."
                               : "6 to 64 characters";
    draw_lines(g, cr, failed ? st->pair.error : hint, x, field.y + 42.0, w, 16.0, 2, &k_text,
               failed ? pal->destructive : pal->fg_secondary);
}

static void draw_settings(const tr_gfx_t *g, cairo_t *cr, const tr_layout_t *l, const tr_palette_t *pal,
                          const tr_panel_state_t *st) {
    static const char *const meaning[] = {"Everyone nearby can ask to send files or to pair.",
                                          "Others cannot ask, and do not see its name.",
                                          "Nearby devices cannot find or reach it."};
    tr_rect_t c = l->pairing_card;
    double x = c.x + PAD, w = c.w - 2.0 * PAD, right = x + w;
    bool failed = st->pair.error[0] != '\0', asked = strcmp(st->pair.removing, TR_PAIR_PASSKEY_ITEM) == 0;
    tr_panel_draw_text_box(g, cr, "Who can reach this computer", x, c.y + 52.0, w, 18.0, &k_label, pal->fg);
    tr_panel_draw_seg_control_bg(g, cr, (tr_rect_t){x, c.y + 76.0, w, 28.0}, pal);
    tr_panel_draw_text_box(g, cr, failed ? st->pair.error : meaning[st->nearby_who], x, c.y + 108.0, w, 18.0, &k_sub,
                           failed ? pal->destructive : pal->fg_secondary);

    tr_panel_draw_hline(g, cr, x, right, c.y + 133.5, pal->divider);
    tr_panel_draw_text_box(g, cr, asked ? "Remove the passkey?" : "Passkey", x, c.y + 140.0, w - 150.0, 18.0, &k_label,
                           pal->fg);
    tr_panel_draw_text_box(g, cr, asked ? "Paired devices stay." : st->nearby_passkey ? "Set" : "Not set", x,
                           c.y + 157.0, w - 150.0, 16.0, &k_sub, pal->fg_secondary);
    tr_panel_draw_hline(g, cr, x, right, c.y + 180.5, pal->divider);

    size_t count = st->nearby_paired_count;
    tr_panel_draw_text_box(g, cr, "Paired devices", x, c.y + 188.0, w, 18.0, &k_label, pal->fg);
    if (count == 0) {
        tr_panel_draw_text_box(g, cr, "None yet. Choose Pair beside a device.", x, c.y + LIST_Y, w, 18.0, &k_sub,
                               pal->fg_secondary);
    }
    for (size_t i = 0; i < l->pairing_rows && st->pair.top + i < count; ++i) {
        const tr_panel_paired_t *d = &st->nearby_paired[st->pair.top + i];
        double y = c.y + LIST_Y + (double)i * ROW_H;
        asked = strcmp(st->pair.removing, d->id) == 0;
        double room = w - (asked ? 152.0 : 78.0);
        if (i > 0) tr_panel_draw_hline(g, cr, x, right, y + 0.5, pal->divider);
        tr_panel_draw_text_box(g, cr, d->name, x, y + 5.0, room, 18.0, &k_name, pal->fg);
        tr_panel_draw_text_box(g, cr, asked ? "Remove this device?" : d->code, x, y + 23.0, room, 16.0, &k_sub,
                               pal->fg_secondary);
    }
    if (st->nearby_passkey && st->pair.removing[0] && strcmp(st->pair.removing, TR_PAIR_PASSKEY_ITEM) != 0) {
        draw_lines(g, cr, TR_NEARBY_REMOVED_HINT, x, c.y + c.h - PAD - BTN_H - 6.0, w - 90.0, 14.0, 3, &k_sub, pal->fg);
    } else if (count > l->pairing_rows) {
        char line[80];
        snprintf(line, sizeof(line), "%zu to %zu of %zu · scroll for more", st->pair.top + 1,
                 st->pair.top + l->pairing_rows, count);
        tr_panel_draw_text_box(g, cr, line, x, c.y + c.h - PAD - BTN_H, w - 90.0, BTN_H, &k_sub, pal->fg_secondary);
    }
}

static void draw_button(const tr_gfx_t *g, cairo_t *cr, const tr_sheet_btn_t *b, tr_hit_t hovered, tr_hit_t pressed,
                        const tr_palette_t *pal) {
    bool hot = hovered.kind == TR_HIT_PAIRING_BUTTON && hovered.peer_index == b->id;
    bool down = pressed.kind == TR_HIT_PAIRING_BUTTON && pressed.peer_index == b->id;
    tr_rect_t r = b->r;
    switch (b->style) {
    case TR_SHEET_BTN_PLAIN:
        tr_panel_draw_secondary_btn(g, cr, r, b->label, false, hot, down, &k_button, pal);
        break;
    case TR_SHEET_BTN_PRIMARY:
        tr_panel_draw_primary_btn_chrome(g, cr, r, 8.0, down ? pal->accent_press : hot ? pal->accent_hover : pal->accent,
                                         pal);
        tr_panel_draw_text_box(g, cr, b->label, r.x, r.y, r.w, r.h, &k_button, pal->accent_fg);
        break;
    case TR_SHEET_BTN_CHOSEN:
        tr_panel_fill_stroke_rounded_rect(g, cr, r.x, r.y, r.w, r.h, 6.0, pal->accent, tr_panel_rgba_make(0, 0, 0, 0), 0.0);
        tr_panel_draw_text_box(g, cr, b->label, r.x, r.y, r.w, r.h, &k_choice, pal->accent_fg);
        break;
    case TR_SHEET_BTN_CHOICE:
        tr_panel_draw_text_box(g, cr, b->label, r.x, r.y, r.w, r.h, &k_choice, hot ? pal->fg : pal->fg_secondary);
        break;
    }
}

static const char *title(const tr_panel_state_t *st) {
    if (st->pair.sheet == TR_PANEL_SHEET_SETTINGS) return "Nearby sharing";
    if (st->pair.sheet == TR_PANEL_SHEET_PEER_PASSKEY) return "Use their passkey";
    if (st->pair.sheet == TR_PANEL_SHEET_OWN_PASSKEY) return st->nearby_passkey ? "Change the passkey" : "Set a passkey";
    if (is_state(st, "paired")) return "Paired";
    return is_state(st, "failed") ? "Not paired" : TR_NEARBY_PAIR_HEADING;
}

void tr_panel_pairing_draw(const tr_gfx_t *g, cairo_t *cr, const tr_layout_t *l, const tr_palette_t *pal,
                           const tr_panel_state_t *st, tr_hit_t hovered, tr_hit_t pressed) {
    if (st->pair.sheet == TR_PANEL_SHEET_NONE) return;
    tr_rect_t c = l->pairing_card;
    g->set_source_rgba(cr, 0.0, 0.0, 0.0, 0.62);
    g->rectangle(cr, 0.0, 0.0, (double)l->width, (double)l->height);
    g->fill(cr);
    tr_panel_fill_stroke_rounded_rect(g, cr, c.x, c.y, c.w, c.h, (double)TR_CARD_RADIUS, pal->surface,
                                      pal->border_strong, 1.0);
    tr_panel_draw_text_box(g, cr, title(st), c.x + PAD, c.y + 14.0, c.w - 2.0 * PAD, 22.0, &k_title, pal->fg);
    tr_panel_draw_hline(g, cr, c.x + PAD, c.x + c.w - PAD, c.y + 43.5, pal->divider);
    if (st->pair.sheet == TR_PANEL_SHEET_SETTINGS) {
        draw_settings(g, cr, l, pal, st);
    } else if (st->pair.sheet == TR_PANEL_SHEET_PAIR) {
        draw_pair(g, cr, c, pal, st);
    } else {
        draw_passkey(g, cr, c, pal, st);
    }
    for (size_t i = 0; i < l->pairing_btn_count; ++i) draw_button(g, cr, &l->pairing_btns[i], hovered, pressed, pal);
}

void tr_panel_pairing_draw_links(const tr_gfx_t *g, cairo_t *cr, const tr_layout_t *l, const tr_palette_t *pal,
                                 const tr_panel_state_t *st, tr_hit_t hovered) {
    static const char *const who[] = {"Reachable by everyone nearby", "Reachable by paired devices only",
                                      "Hidden from nearby devices"};
    tr_rect_t r = l->nearby_settings, link = l->nearby_paired;
    if (r.w <= 0.0) return;
    bool hot = hovered.kind == TR_HIT_NEARBY_SETTINGS;
    tr_rgba_t col = hot ? pal->fg : pal->fg_secondary;
    tr_panel_draw_text_box(g, cr, who[st->nearby_who], r.x, r.y, r.w - 18.0, r.h, &k_link, col);
    tr_panel_draw_icon_chevron_down(g, cr, r.x + r.w - 7.0, r.y + r.h * 0.5, col);
    if (link.w <= 0.0) return;
    char own[64];
    snprintf(own, sizeof(own), "This computer's code: %s", st->nearby_code);
    tr_panel_draw_text_box(g, cr, own, l->peers_card.x + 2.0, link.y, l->peers_card.w - link.w - 6.0, link.h, &k_sub,
                           pal->fg_secondary);
    tr_panel_draw_text_box(g, cr, "Paired devices", link.x, link.y, link.w - 2.0, link.h, &k_link,
                           hot ? pal->fg : pal->accent_icon);
}
