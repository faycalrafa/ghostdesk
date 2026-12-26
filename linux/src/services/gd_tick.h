#pragma once

#include <stdint.h>

#define GD_TICK_US 20000

/* When the step after the one planned for `previous` is due, in microseconds. A late clock catches
 * up at most two steps; a longer stop is forgotten. */
static inline uint64_t gd_tick_next(uint64_t previous, uint64_t now) {
    const uint64_t next = previous + GD_TICK_US;
    return now > next + 2 * GD_TICK_US ? now : next;
}
