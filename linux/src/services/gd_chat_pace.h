#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint64_t sent, acked, step_from;
    int64_t step_ms, low_ms;
    double rate;
    size_t window;
    struct {
        uint64_t end;
        int64_t ms;
    } ring[64];
    unsigned at;
} gd_pace_t;

void gd_pace_init(gd_pace_t *p, uint64_t from);
void gd_pace_sent(gd_pace_t *p, size_t bytes, int64_t now);
void gd_pace_got(gd_pace_t *p, uint64_t total, int64_t now);
size_t gd_pace_room(const gd_pace_t *p);
size_t gd_pace_packet(const gd_pace_t *p);
