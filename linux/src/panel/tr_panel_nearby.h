#pragma once

#include "tr_json.h"
#include "tr_panel_internal.h"

/* The panel's part of nearby sharing: what the host lists, requests and clicks. The account
 * sheets are in tr_panel_account.h, the device list in tr_panel_rows.h. */

/* ---- tr_panel_nearby.c ---- */

/* Fills the nearby fields of `st` from the answer to GET /api/nearby; false, with
 * none left, when it is not one. */
bool tr_panel_nearby_parse(const char *json, size_t len, tr_panel_state_t *st);
void tr_panel_nearby_fetch(tr_panel_state_t *st);
void tr_panel_nearby_preview(tr_panel_state_t *st);
/* Copies the rows, and shows how a transfer ended when `dst` was following it.
 * Call before the sessions are copied. */
void tr_panel_nearby_merge(tr_panel_state_t *dst, const tr_panel_state_t *src);
/* True while a request, transfer or pairing is open, in either direction. */
bool tr_panel_nearby_busy(const tr_panel_state_t *st);
/* Makes the next merges report how this transfer ended. */
void tr_panel_nearby_follow(tr_panel_state_t *st, const char *transfer);
const tr_panel_nearby_row_t *tr_panel_nearby_device(const tr_panel_state_t *st, const char *id);

/* Asks the host to send. Blocks: for worker threads. On failure `err` holds a
 * sentence to show. */
bool tr_panel_nearby_send(uint16_t port, const char *device_id, char *const *paths, size_t count,
                          char out_transfer[17], char *err, size_t err_cap);
/* Posts and frees `body`, which is wiped. `out`, unless NULL, gets the string `key` of the
 * answer. On failure `err` holds a sentence to show. */
bool tr_panel_nearby_post(uint16_t port, const char *path, tr_jb_t *body, int timeout_ms, const char *key,
                          char out[17], char *err, size_t err_cap);
void tr_panel_nearby_click(tr_wl_panel_t *p, tr_hit_t hit);

/* ---- tr_panel_nearby_view.c ---- */

/* Hit inside request `index`, drawn at `row`; TR_HIT_NONE between its buttons. */
tr_hit_t tr_panel_nearby_hit(const tr_panel_state_t *st, size_t index, const tr_rect_t *row,
                             double x, double y);
void tr_panel_nearby_buttons(const tr_rect_t *row, tr_rect_t *refuse, tr_rect_t *accept,
                             tr_rect_t *cancel);
void tr_panel_nearby_draw_row(const tr_gfx_t *g, cairo_t *cr, const tr_palette_t *pal,
                              const tr_panel_state_t *st, size_t index, const tr_rect_t *row,
                              bool divider, tr_hit_t hovered, tr_hit_t pressed);
void tr_panel_nearby_draw_icon(const tr_gfx_t *g, cairo_t *cr, double cx, double cy, bool phone, tr_rgba_t col);
/* `parts` in one line. What does not fit is taken from the names: from part `last`,
 * then from part `first`. */
void tr_panel_nearby_draw_parts(const tr_gfx_t *g, cairo_t *cr, const char *const *parts, int count, int first,
                                int last, double x, double y, double w, tr_rgba_t col);
/* The message above the footer, on two lines when it is long. */
void tr_panel_draw_toast(const tr_gfx_t *g, cairo_t *cr, const tr_layout_t *l,
                         const tr_palette_t *pal, const char *text);
