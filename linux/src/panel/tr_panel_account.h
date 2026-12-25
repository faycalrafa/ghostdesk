#pragma once

#include "tr_json.h"
#include "tr_panel_internal.h"

/* The account in the panel: the setup of username and passkey, and the settings of nearby
 * sharing. A typed passkey is only ever in tr_wl_panel_t.passkey (`text`, and `first` for the
 * repeat) and in the request that carries it; the state, which is copied and drawn, holds the
 * number of characters. */

/* Buttons on the sheets: the peer_index of a TR_HIT_PAIRING_BUTTON. */
enum {
    TR_ACCOUNT_BTN_CLOSE, /* Later, Cancel, Close */
    TR_ACCOUNT_BTN_SAVE,
    TR_ACCOUNT_BTN_WHO, /* and the next two, in the order of tr_panel_who_t */
    TR_ACCOUNT_BTN_CHANGE = TR_ACCOUNT_BTN_WHO + 3,
    TR_ACCOUNT_BTN_REMOVE, /* the account */
    TR_ACCOUNT_BTN_KEEP,
    TR_ACCOUNT_BTN_CONFIRM,
    TR_ACCOUNT_BTN_FIELD, /* and the next two: username, passkey, repeat */
    TR_ACCOUNT_BTN_ROW = TR_ACCOUNT_BTN_FIELD + 3, /* and the following: Remove beside a paired device */
};

/* In `acct.removing`, where otherwise the id of a device is */
#define TR_ACCOUNT_ITEM "account"
#define TR_KEY_TAB 15

/* ---- tr_panel_account_state.c ---- */

/* In the order of tr_panel_who_t */
extern const char *const tr_panel_who_names[];
/* The account, paired devices and pairing in the answer to GET /api/nearby */
void tr_panel_account_parse(const tr_jv_t *root, tr_panel_state_t *st);
/* Copies them, opens the setup the first time there is no answer to it, and says how a
 * pairing that the panel asked for ended. */
void tr_panel_account_merge(tr_panel_state_t *dst, const tr_panel_state_t *src, int64_t now);
bool tr_panel_account_busy(const tr_panel_state_t *st);

/* ---- tr_panel_account.c ---- */

void tr_panel_account_open_settings(tr_wl_panel_t *p);
/* After a merge: asks for the keyboard when the setup has just opened by itself. */
void tr_panel_account_sync(tr_wl_panel_t *p);
void tr_panel_account_click(tr_wl_panel_t *p, int button);
/* True when the key was meant for an open sheet. */
bool tr_panel_account_key(tr_wl_panel_t *p, uint32_t key);
/* True when a sheet took the turn of the wheel. */
bool tr_panel_account_scroll(tr_wl_panel_t *p, double delta);
/* Before the panel ends: wipes what was typed. */
void tr_panel_account_end(tr_wl_panel_t *p);

/* ---- tr_panel_account_view.c ---- */

void tr_panel_account_layout(const tr_panel_state_t *st, tr_layout_t *l);
tr_hit_t tr_panel_account_hit(const tr_layout_t *l, double x, double y);
void tr_panel_account_draw(const tr_gfx_t *g, cairo_t *cr, const tr_layout_t *l, const tr_palette_t *pal,
                           const tr_panel_state_t *st, tr_hit_t hovered, tr_hit_t pressed);
/* Who can reach this computer, its code and the way to the account, above the devices */
void tr_panel_account_draw_links(const tr_gfx_t *g, cairo_t *cr, const tr_layout_t *l, const tr_palette_t *pal,
                                 const tr_panel_state_t *st, tr_hit_t hovered);
