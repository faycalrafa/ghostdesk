#pragma once

#include "gd_services.h"

/* The service "link" (icm/docs/nearby-services.md, B4 and B5): own devices and friends that are
 * only reachable over Bluetooth agree on a temporary direct Wi-Fi network. gd_services registers it
 * when this module is linked in.
 *
 * The asker sends {"op":"wifi","can":["host","join"],"inuse":bool}. The answer's "role" says what
 * the asked device does. Whoever hosts sends {"t":"net","ssid","pass","port"} once the network is
 * up; the other side joins, reaches it and sends {"t":"up","ip","port"}; the host answers
 * {"t":"up"}. {"t":"fail","why"}: busy, denied, radio or timeout. */

typedef struct gd_link gd_link_t;

/* Restores a Wi-Fi left by a crash and adds itself to the registry, which stops and frees it. */
gd_link_t *gd_link_new(gd_services_t *s, tr_nearby_trust_t *trust);
/* Registers with the nearby engine and becomes its way to a fast route. */
void gd_link_serve(gd_link_t *l);
void gd_link_screen_probe(gd_link_t *l, bool (*fn)(void *user), void *user);
/* Brings up a direct route to the device; blocks until it is there or has failed. */
bool gd_link_upgrade(gd_link_t *l, const char *device_id);

#ifdef GD_LINK_TEST_HOOKS
void gd_link_test_times(int setup_ms, int idle_ms);
#endif
