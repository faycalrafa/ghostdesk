#pragma once

/* The packets of the service "remote" (icm/docs/nearby-services.md, C5), and what one channel
 * holds down. No devices and no clock of its own: both are given by the caller. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GD_REMOTE_HOLD_MS 1000
#define GD_REMOTE_TEXT_MAX 1024
#define GD_REMOTE_PAYLOAD_MAX 1024
#define GD_REMOTE_HELD_MAX 24

enum {
    GD_REMOTE_ACTION = 0x10,
    GD_REMOTE_MOVE = 0x11,
    GD_REMOTE_BUTTON = 0x12,
    GD_REMOTE_SCROLL = 0x13,
    GD_REMOTE_TEXT = 0x14,
    GD_REMOTE_KEY = 0x15,
    GD_REMOTE_POINT = 0x16,
    GD_REMOTE_PAD_CONNECT = 0x20,
    GD_REMOTE_PAD_STATE = 0x21,
    GD_REMOTE_PAD_DISCONNECT = 0x22,
};

typedef enum { GD_REMOTE_OK, GD_REMOTE_IGNORE, GD_REMOTE_INVALID } gd_remote_result_t;

typedef struct {
    uint8_t kind;
    bool down;           /* action, button, key */
    uint8_t code;        /* action 1 to 19, or button 0 to 2, or point phase 0 move, 1 down, 2 up */
    uint8_t mods;        /* key: 1 Shift, 2 Ctrl, 4 Alt, 8 Meta */
    int16_t dx, dy;      /* move, scroll */
    uint16_t x, y;       /* point: parts of 65535 of the shared picture */
    char dom[25];        /* key */
    const uint8_t *data; /* text and gamepad: the payload itself */
    size_t len;
} gd_remote_event_t;

/* IGNORE for an unknown kind or action; INVALID for a wrong length or content. */
gd_remote_result_t gd_remote_decode(uint8_t kind, const uint8_t *data, size_t len, gd_remote_event_t *out);
/* A newer packet may take the place of an older one. Of the points only a move may. */
bool gd_remote_droppable(uint8_t kind, const uint8_t *data, size_t len);
/* The evdev key of an action; 0 for power and anything unknown. Home is KEY_LEFTMETA. */
uint32_t gd_remote_action_key(uint8_t action);

typedef struct {
    void (*key)(void *user, uint32_t code, bool down);
    void (*button)(void *user, int i, bool down);
    void (*point)(void *user, uint16_t x, uint16_t y, bool down);
    void *user;
} gd_remote_out_t;

typedef struct {
    struct {
        uint16_t code;
        uint8_t implied; /* modifiers pressed because of this key */
        int64_t until;
    } key[GD_REMOTE_HELD_MAX];
    size_t keys;
    int64_t button[3]; /* 0 when up */
    int64_t point;     /* the pointer's button, likewise */
    uint16_t point_x, point_y;
} gd_remote_held_t;

/* Presses or releases `code` with the modifiers `mods` (as in the packet). A repeated press
 * only extends the hold. */
void gd_remote_hold_key(gd_remote_held_t *h, const gd_remote_out_t *out, uint32_t code, uint8_t mods, bool down,
                        int64_t now_ms);
void gd_remote_hold_button(gd_remote_held_t *h, const gd_remote_out_t *out, int i, bool down, int64_t now_ms);
/* Moves the pointer; phase 1 presses, 2 releases. While pressed, phase 0 and 1 extend the hold. */
void gd_remote_hold_point(gd_remote_held_t *h, const gd_remote_out_t *out, uint8_t phase, uint16_t x, uint16_t y,
                          int64_t now_ms);
/* Releases what was not repeated for GD_REMOTE_HOLD_MS. */
void gd_remote_held_tick(gd_remote_held_t *h, const gd_remote_out_t *out, int64_t now_ms);
void gd_remote_release_all(gd_remote_held_t *h, const gd_remote_out_t *out);

/* Where the shared picture is on the whole desktop, in any one unit; all 0: it is the whole desktop. */
void gd_remote_area(int x, int y, int w, int h, int total_w, int total_h);
/* A point of the shared picture becomes one of the whole desktop, both as parts of 65535. */
void gd_remote_area_map(uint16_t *x, uint16_t *y);
