#pragma once

#include "gd_services.h"

/* The service "remote" (icm/docs/nearby-services.md, C5): another device controls this computer,
 * or this computer's page controls another device. gd_services registers it when this module is
 * linked in. */

typedef struct gd_remote gd_remote_t;

/* Adds itself to the registry, which stops and frees it. NULL on failure. */
gd_remote_t *gd_remote_new(gd_services_t *s, tr_nearby_trust_t *trust);
/* Registers with the nearby engine; channels may come from here on. */
void gd_remote_serve(gd_remote_t *r);
/* This friend may no longer control without asking: what it controls now ends at once. */
void gd_remote_revoke(gd_remote_t *r, const char *device_id);
