#pragma once

#include "gd_services.h"

typedef struct gd_can gd_can_t;

typedef struct {
    char app[16];
    bool control, picture, live, busy, old;
    int rtt_ms;
    int64_t at_ms;
} gd_can_answer_t;

gd_can_t *gd_can_new(gd_services_t *s, tr_nearby_trust_t *trust);
void gd_can_serve(gd_can_t *c);
/* Asks a device what it can do (R26). False when not in reach or open failed. */
bool gd_can_ask(gd_can_t *c, const char *device);
/* Copies the cached answer younger than 60 s. */
bool gd_can_of(gd_can_t *c, const char *device, gd_can_answer_t *out);
