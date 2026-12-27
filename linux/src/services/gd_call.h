#pragma once

#include "gd_services.h"

#include <stdint.h>

/* The service "call" (contract R9, icm/docs/reach.md): one call at a time between two people. The
 * host rings, answers and hands the WebRTC signals on; sound and pictures are the page's. gd_services
 * registers it when this module is linked in. gd_call.c holds the states, gd_call_serve.c is the service,
 * gd_call_page.c what the hub page sees and does, gd_call_bridge.c the way of the pictures over the
 * route `reach`. */

typedef struct gd_call gd_call_t;

/* Adds itself to the registry, which stops and frees it. NULL on failure. */
gd_call_t *gd_call_new(gd_services_t *s, tr_nearby_trust_t *trust);
/* Who is who, of the chat. Before gd_call_serve(). Without it only friends can ring. */
void gd_call_people(gd_call_t *c, gd_people_t people);
/* Registers with the nearby engine; channels may come from here on. */
void gd_call_serve(gd_call_t *c);
/* May this device control this computer now: it was allowed, the screen is shared, the call is open. */
bool gd_call_has_control(gd_call_t *c, const char *device);

#ifdef TR_NEARBY_TEST_HOOKS
/* The program that must be there for this computer to ring; kept, not copied. */
void gd_call_test_program(const char *program);
/* Moves the clock of the ringing forward, for every instance. */
void gd_call_test_advance(int64_t ms);
#endif
