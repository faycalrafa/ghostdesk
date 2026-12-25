#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The rules of one walkie-talkie channel (icm/docs/nearby-services.md, C6): who is in it and who
 * may speak. No thread, no socket and no clock: the caller gives the time in milliseconds and
 * locks. Members are numbered 1 to GD_WALKIE_MEMBERS_MAX. */

#define GD_WALKIE_MEMBERS_MAX 16
#define GD_WALKIE_TALK_MS 60000
#define GD_WALKIE_SILENCE_MS 1000
#define GD_WALKIE_PAUSE_MS 1000
#define GD_WALKIE_NAME_MAX 24     /* code points of a channel name */
#define GD_WALKIE_CALLSIGN_MAX 16 /* code points */
#define GD_WALKIE_NAME_CAP (4 * GD_WALKIE_NAME_MAX + 1)
#define GD_WALKIE_CALLSIGN_CAP (4 * GD_WALKIE_CALLSIGN_MAX + 1)

typedef struct {
    bool in[GD_WALKIE_MEMBERS_MAX];
    uint64_t paused_until[GD_WALKIE_MEMBERS_MAX];
    int floor; /* who speaks; 0 is free */
    uint64_t since, heard;
} gd_walkie_room_t;

typedef enum { GD_WALKIE_GRANTED, GD_WALKIE_BUSY, GD_WALKIE_WAIT, GD_WALKIE_NOBODY } gd_walkie_floor_t;

void gd_walkie_room_init(gd_walkie_room_t *r);
/* The lowest free number, or 0 when the channel is full. */
int gd_walkie_room_join(gd_walkie_room_t *r);
void gd_walkie_room_leave(gd_walkie_room_t *r, int member);
int gd_walkie_room_count(const gd_walkie_room_t *r);
/* The first request wins. Asking again while speaking is granted. */
gd_walkie_floor_t gd_walkie_room_ask_floor(gd_walkie_room_t *r, int member, uint64_t now_ms);
/* Ends this member's talk, if it speaks. */
void gd_walkie_room_release(gd_walkie_room_t *r, int member, uint64_t now_ms);
/* True when this member may be heard; anybody else's sound is thrown away. */
bool gd_walkie_room_sound(gd_walkie_room_t *r, int member, uint64_t now_ms);
/* Ends a talk that is too long or silent. Returns whose, or 0. */
int gd_walkie_room_tick(gd_walkie_room_t *r, uint64_t now_ms);

/* Copies at most `max` code points of `in` into `out` (4 * max + 1 bytes), control characters as
 * spaces. Returns how many code points `in` has; 0, with "", for none or for bad UTF-8. */
size_t gd_walkie_text(const char *in, size_t len, size_t max, char *out);
