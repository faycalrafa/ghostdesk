#pragma once

#include "tr_panel_view.h"

/* The still mascot (icm/_rules/14-mascot.md): only the moods the panel shows. */
typedef enum {
    TR_PANEL_GHOST_SEARCHING,
    TR_PANEL_GHOST_WORKING,
    TR_PANEL_GHOST_OFFLINE,
    TR_PANEL_GHOST_HAPPY,
} tr_panel_ghost_mood_t;

/* (cx, cy) is the centre of the 64 x 64 body box drawn `size` wide; t is seconds, 0 the still frame.
 * Draws nothing when Cairo lacks a symbol the ghost needs. */
void tr_panel_draw_ghost(const tr_gfx_t *g, cairo_t *cr, tr_panel_ghost_mood_t mood,
                         double cx, double cy, double size, double t);

/* True while the update sheet shows an update in progress; sets the mood to draw. */
bool tr_panel_ghost_update_mood(const tr_panel_state_t *st, tr_panel_ghost_mood_t *mood);

/* Off by default, so previews and tests draw the still frame. */
void tr_panel_ghost_set_animated(bool on);
double tr_panel_ghost_time(int64_t now_ms);

/* The live panel's redraw timer (tr_panel_runtime.c): marks the panel dirty when a frame is due and
 * returns how long the loop may sleep before the next one, or -1 for no limit. */
void tr_panel_ghost_stop(void);
#ifdef TR_PANEL_GHOST_TICK
#include "tr_panel_internal.h"
int tr_panel_ghost_tick(tr_wl_panel_t *p, int64_t now_ms);
#endif
