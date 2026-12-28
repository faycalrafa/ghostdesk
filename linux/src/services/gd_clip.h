#pragma once

#include "gd_services.h"

/* The service "clip" (contract R12, icm/docs/reach.md): text or one picture put into the clipboard
 * of an own device. Everything is kept in memory only and wiped; nothing is logged. */

/* Adds itself to the registry, which stops and frees it, and to the nearby engine. */
void gd_clip_new(gd_services_t *s, tr_nearby_trust_t *trust);
