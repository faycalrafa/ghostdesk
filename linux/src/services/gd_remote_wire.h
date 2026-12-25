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
    GD_REMOTE_PAD_CONNECT = 0x20,
    GD_REMOTE_PAD_STATE = 0x21,
    GD_REMOTE_PAD_DISCONNECT = 0x22,
};

typedef enum { GD_REMOTE_OK, GD_REMOTE_IGNORE, GD_REMOTE_INVALID } gd_remote_result_t;

typedef struct {
    uint8_t kind;
    bool down;           /* action, button, key */
    uint8_t code;        /* action 1 to 19, or button 0 to 2 */
    uint8_t mods;        /* key: 1 Shift, 2 Ctrl, 4 Alt, 8 Meta */
    int16_t dx, dy;      /* move, scroll */
    char dom[25];        /* key */
    const uint8_t *data; /* text and gamepad: the payload itself */
    size_t len;
} gd_remote_event_t;

/* IGNORE for an unknown kind or action; INVALID for a wrong length or content. */
gd_remote_result_t gd_remote_decode(uint8_t kind, const uint8_t *data, size_t len, gd_remote_event_t *out);
/* A newer packet may take the place of an older one. */
bool gd_remote_droppable(uint8_t kind);
/* The evdev key of an action; 0 for power and anything unknown. Home is KEY_LEFTMETA. */
uint32_t gd_remote_action_key(uint8_t action);

typedef struct {
    void (*key)(void *user, uint32_t code, bool down);
    void (*button)(void *user, int i, bool down);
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
} gd_remote_held_t;

/* Presses or releases `code` with the modifiers `mods` (as in the packet). A repeated press
 * only extends the hold. */
void gd_remote_hold_key(gd_remote_held_t *h, const gd_remote_out_t *out, uint32_t code, uint8_t mods, bool down,
                        int64_t now_ms);
void gd_remote_hold_button(gd_remote_held_t *h, const gd_remote_out_t *out, int i, bool down, int64_t now_ms);
/* Releases what was not repeated for GD_REMOTE_HOLD_MS. */
void gd_remote_held_tick(gd_remote_held_t *h, const gd_remote_out_t *out, int64_t now_ms);
void gd_remote_release_all(gd_remote_held_t *h, const gd_remote_out_t *out);
