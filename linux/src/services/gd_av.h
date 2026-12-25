#pragma once

#include "gd_services.h"

/* The service "av" (icm/docs/nearby-services.md, C8). This computer uses another device's
 * speaker, microphone or camera, or plays what another device's apps send. Its own microphone
 * and camera are never given. gd_services registers it when this module is linked in.
 *
 * Page actions: start {"id","mode",("all","width","height","fps")}; stop, mute {"on"}, volume
 * {"level"}, camera {"facing","torch"} and all {"on"}, each with {"channel"}. */

typedef struct gd_av gd_av_t;

/* Adds itself to the registry, which stops and frees it. Puts back a default output left by a
 * crash. NULL on failure. */
gd_av_t *gd_av_new(gd_services_t *s, tr_nearby_trust_t *trust);
/* Registers with the nearby engine; channels may come from here on. */
void gd_av_serve(gd_av_t *a);
