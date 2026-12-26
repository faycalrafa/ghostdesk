#pragma once

#include "gd_services.h"

/* The service "screen" (icm/docs/nearby-services.md, C10): one picture of a device's screen.
 * gd_services registers it when this module is linked in.
 *
 * Page actions: shoot {"id"} gives {"channel"}; drop {"channel"} forgets a picture or a request.
 * State: {"shots":[{"id","channel","state":"asking"|"loading"|"ready"|"failed","why","width",
 * "height","done","bytes"}]}. A picture is kept in memory for a minute, one for each device. */

typedef struct gd_screen gd_screen_t;

/* Adds itself to the registry, which stops and frees it. NULL on failure. */
gd_screen_t *gd_screen_new(gd_services_t *s, tr_nearby_trust_t *trust);
/* Registers with the nearby engine; channels may come from here on. */
void gd_screen_serve(gd_screen_t *g);
/* What takes the picture of this computer; without it, every request is `unavailable`. */
void gd_screen_source(gd_screen_t *g, gd_still_fn fn, void *user);
/* Calls `fn` with the finished picture of this channel; false when there is none. */
bool gd_screen_picture(gd_screen_t *g, const char *channel, gd_picture_fn fn, void *user);

#ifdef GD_SCREEN_TEST_HOOKS
/* How long a picture may take, and how long it is kept. */
void gd_screen_test_times(int total_ms, int keep_ms);
#endif
