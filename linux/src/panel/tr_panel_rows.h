#pragma once

#include "tr_panel_view.h"

/* The device list: one row per device, grouped by whose it is. */

/* ---- tr_panel_rows.c ---- */

/* Builds `st->rows` from the sessions, the nearby rows and the Tailscale computers, and notes
 * in `nearby_moved_ms` when other rows are where they were. Call after any of them changes. */
void tr_panel_rows_build(tr_panel_state_t *st);
/* Uses the username of this computer, but is not one of the paired devices. */
bool tr_panel_rows_lookalike(const tr_panel_state_t *st, const char *id, const char *user);
/* All rows together */
double tr_panel_rows_height(const tr_panel_state_t *st);
tr_rect_t tr_panel_row_rect(const tr_layout_t *l, const tr_panel_state_t *st, size_t index, double scroll_y);

/* ---- tr_panel_rows_view.c ---- */

tr_hit_t tr_panel_rows_hit(const tr_layout_t *l, const tr_panel_state_t *st, double scroll_y, double x, double y);
/* The device whose row is at this height, or "". */
const char *tr_panel_rows_device_at(const tr_layout_t *l, const tr_panel_state_t *st, double scroll_y, double y);
void tr_panel_rows_draw(const tr_gfx_t *g, cairo_t *cr, const tr_layout_t *l, const tr_palette_t *pal,
                        const tr_panel_state_t *st, double scroll_y, tr_hit_t hovered, tr_hit_t pressed,
                        int64_t now_ms);
