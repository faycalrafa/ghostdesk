#pragma once

#include "tr_json.h"
#include "tr_panel_internal.h"

/* Pairing in the panel: the sheets for a pairing, for typing a passkey, and for the
 * settings of nearby sharing. A typed passkey is only ever in tr_wl_panel_t.passkey and in the
 * request that carries it; the state, which is copied and drawn, holds the number of characters. */

/* Buttons on the sheets: the peer_index of a TR_HIT_PAIRING_BUTTON. */
enum {
    TR_PAIR_BTN_CLOSE, /* Cancel, Close, Done */
    TR_PAIR_BTN_MATCH,
    TR_PAIR_BTN_USE_PASSKEY,
    TR_PAIR_BTN_SUBMIT,
    TR_PAIR_BTN_WHO, /* and the next two, in the order of tr_panel_who_t */
    TR_PAIR_BTN_PASSKEY_SET = TR_PAIR_BTN_WHO + 3,
    TR_PAIR_BTN_PASSKEY_REMOVE,
    TR_PAIR_BTN_UNPAIR, /* Remove, on the sheet of the pairing itself */
    TR_PAIR_BTN_KEEP,
    TR_PAIR_BTN_CONFIRM,
    TR_PAIR_BTN_ROW, /* and the following: Remove beside a paired device */
};

/* In `pair.removing`, where otherwise the id of a device is */
#define TR_PAIR_PASSKEY_ITEM "passkey"

/* ---- tr_panel_pairing_state.c ---- */

/* In the order of tr_panel_who_t */
extern const char *const tr_panel_who_names[];
/* The pairing fields in the answer to GET /api/nearby */
void tr_panel_pairing_parse(const tr_jv_t *root, tr_panel_state_t *st);
/* Copies them, follows the pairing on screen and shows a new request. */
void tr_panel_pairing_merge(tr_panel_state_t *dst, const tr_panel_state_t *src, int64_t now);
bool tr_panel_pairing_busy(const tr_panel_state_t *st);
/* Has this pairing come to its end? */
bool tr_panel_pairing_over(const tr_panel_pairing_t *with);
/* Somebody typed this computer's passkey, so its owner was told but not asked. */
bool tr_panel_pairing_unasked(const tr_panel_pairing_t *with);

/* ---- tr_panel_pairing.c ---- */

void tr_panel_pairing_open_settings(tr_wl_panel_t *p);
/* Asks this device to pair, by comparing a number. */
void tr_panel_pairing_start(tr_wl_panel_t *p, const tr_panel_nearby_row_t *device);
void tr_panel_pairing_click(tr_wl_panel_t *p, int button);
/* True when the key was meant for an open sheet. */
bool tr_panel_pairing_key(tr_wl_panel_t *p, uint32_t key);
/* True when a sheet took the turn of the wheel. */
bool tr_panel_pairing_scroll(tr_wl_panel_t *p, double delta);
/* Before the panel ends: wipes what was typed. */
void tr_panel_pairing_end(tr_wl_panel_t *p);

/* ---- tr_panel_pairing_view.c ---- */

void tr_panel_pairing_layout(const tr_panel_state_t *st, tr_layout_t *l);
tr_hit_t tr_panel_pairing_hit(const tr_layout_t *l, double x, double y);
void tr_panel_pairing_draw(const tr_gfx_t *g, cairo_t *cr, const tr_layout_t *l, const tr_palette_t *pal,
                           const tr_panel_state_t *st, tr_hit_t hovered, tr_hit_t pressed);
/* The choice and the way to the settings, above the devices */
void tr_panel_pairing_draw_links(const tr_gfx_t *g, cairo_t *cr, const tr_layout_t *l, const tr_palette_t *pal,
                                 const tr_panel_state_t *st, tr_hit_t hovered);
