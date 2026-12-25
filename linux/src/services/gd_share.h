#pragma once

#include "gd_services.h"

/* The service "folder" (icm/docs/nearby-services.md, C7): folders of this computer that own
 * devices and friends may look into, and the way into theirs. gd_services registers it when this
 * module is linked in. */

typedef struct gd_folder gd_folder_t;

/* Reads shares.json and adds itself to the registry, which stops and frees it. NULL on failure. */
gd_folder_t *gd_share_new(gd_services_t *s, tr_nearby_trust_t *trust);
/* Registers with the nearby engine; channels may come from here on. */
void gd_share_serve(gd_folder_t *f);
