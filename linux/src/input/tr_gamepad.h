#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct input_event;

typedef enum {
    GD_GAMEPAD_XBOX = 1,
    GD_GAMEPAD_PLAYSTATION = 2
} gd_gamepad_type_t;

/* Button bits 0-14: south, east, west, north, L1, R1, select, start, guide,
 * L3, R3, up, down, left, right. Positive Y is down. */
typedef struct {
    uint16_t buttons;
    int16_t lx, ly, rx, ry;
    uint8_t lt, rt;
} gd_gamepad_state_t;

typedef struct gd_gamepad gd_gamepad_t;

/* Decodes a 17-byte 0x21 state message; anything else returns false. */
bool gd_gamepad_decode(const uint8_t *data, size_t len, uint32_t *seq,
                       gd_gamepad_state_t *out);
bool gd_gamepad_seq_newer(uint32_t seq, uint32_t last);

/* Writes the changes from prev to next plus one SYN_REPORT. Returns the event
 * count, or 0 when nothing changed or cap is too small. */
size_t gd_gamepad_events(gd_gamepad_type_t type, const gd_gamepad_state_t *prev,
                         const gd_gamepad_state_t *next,
                         struct input_event *out, size_t cap);

gd_gamepad_t *gd_gamepad_create(gd_gamepad_type_t type);
void gd_gamepad_update(gd_gamepad_t *pad, const gd_gamepad_state_t *state);
void gd_gamepad_destroy(gd_gamepad_t *pad);

/* NULL when /dev/uinput can be opened, else "missing" or "permission". */
const char *gd_gamepad_unavailable_reason(void);
