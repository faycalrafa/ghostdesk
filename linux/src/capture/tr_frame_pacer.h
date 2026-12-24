#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Decides when the next frame may go out. Steady: one every interval, repeating the last one.
 * Variable: only new frames, never closer together than the interval on average.
 * Times are CLOCK_MONOTONIC microseconds. Not thread safe: one capture thread owns it. */
typedef struct {
    int64_t next_us; /* earliest time for the next frame */
    bool fresh;      /* a frame arrived that was not sent yet */
} gd_frame_pacer_t;

static inline int64_t gd_frame_pacer_interval_us(int fps) {
    return 1000000LL / (int64_t)(fps > 0 ? fps : 60);
}

/* When to look again, or 0 when there is nothing to wait for. */
static inline int64_t gd_frame_pacer_wake_us(const gd_frame_pacer_t *p, bool steady) {
    if (!steady && !p->fresh) return 0;
    return p->next_us > 0 ? p->next_us : 1;
}

/* True when a frame must go out now. Late slots are skipped, never made up. */
static inline bool gd_frame_pacer_take(gd_frame_pacer_t *p, int64_t now_us, int fps, bool steady) {
    if ((!steady && !p->fresh) || now_us < p->next_us) return false;
    int64_t interval = gd_frame_pacer_interval_us(fps);
    p->next_us = (now_us - p->next_us < interval) ? p->next_us + interval : now_us + interval;
    p->fresh = false;
    return true;
}
