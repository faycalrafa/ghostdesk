#pragma once

#include "gd_services.h"

/* The service "cast" (icm/docs/nearby-services.md, C9). This computer casts a file or an address
 * to up to five devices, or opens what another device casts in the browser (the headless build
 * prints the address). gd_services registers it when this module is linked in.
 *
 * Page actions: start {"devices":[id],"what"}, cmd {"do":"play"|"pause"|"seek"|"stop","pos"},
 * add and drop {"device"}, stop {("channel" of one that casts to here)}. */

typedef struct gd_cast gd_cast_t;

/* The one clock every receiver follows. Times in ms. */
typedef struct {
    bool playing, started; /* started: a receiver has begun, so time passes */
    int64_t pos, at, dur;  /* `pos` as of `at`; `dur` 0 when unknown */
} gd_cast_clock_t;

#ifdef GD_CAST_TEST_HOOKS
/* Puts the clock that decides when a page counts as gone `ms` ahead. */
void gd_cast_test_advance(int64_t ms);
#endif

/* The place at `now`, within 0 and the length. */
int64_t gd_cast_clock_pos(const gd_cast_clock_t *k, int64_t now);
/* play, pause or seek; false for anything else. */
bool gd_cast_clock_do(gd_cast_clock_t *k, const char *what, int64_t pos, int64_t now);

/* Casts an open file of a shared folder to the device that asked for it: 0 started, 1 busy, else -1.
 * It owns `fd` in every case. */
int gd_cast_play_fd(gd_cast_t *c, const char *device, int fd, const char *name);
/* Ends the cast when it came from a shared folder; for when a share changes. */
void gd_cast_end_shared(gd_cast_t *c);
/* Adds itself to the registry, which stops and frees it. NULL on failure. */
gd_cast_t *gd_cast_new(gd_services_t *s, tr_nearby_trust_t *trust);
/* Registers with the nearby engine; channels may come from here on. */
void gd_cast_serve(gd_cast_t *c);
/* The web folder that holds the player in cast/. */
void gd_cast_web(gd_cast_t *c, const char *dir);
