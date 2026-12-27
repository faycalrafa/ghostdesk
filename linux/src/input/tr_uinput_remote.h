#pragma once

#include <stdbool.h>
#include <stdint.h>

/* One uinput device "GhostDesk Remote": keyboard, media keys and mouse. A second one, "GhostDesk
 * Pointer", is an absolute mouse and is made at the first point. */

typedef struct tr_uinput_remote tr_uinput_remote_t;

/* NULL when /dev/uinput can be opened, else "missing" or "permission". */
const char *tr_uinput_remote_unavailable_reason(void);
tr_uinput_remote_t *tr_uinput_remote_create(void);
/* `code` is an evdev key, 1 to 248. */
void tr_uinput_remote_key(tr_uinput_remote_t *d, uint32_t code, bool down);
void tr_uinput_remote_move(tr_uinput_remote_t *d, int dx, int dy);
/* 0 left, 1 middle, 2 right. */
void tr_uinput_remote_button(tr_uinput_remote_t *d, int i, bool down);
/* Puts the pointer at x, y (0 to 65535 of the whole desktop) with its left button as `down`. */
void tr_uinput_remote_point(tr_uinput_remote_t *d, uint16_t x, uint16_t y, bool down);
/* 120 is one notch; positive is right and down, as in browsers. */
void tr_uinput_remote_wheel(tr_uinput_remote_t *d, int dx, int dy);
void tr_uinput_remote_release_all(tr_uinput_remote_t *d);
/* Releases what is held first. */
void tr_uinput_remote_destroy(tr_uinput_remote_t *d);
