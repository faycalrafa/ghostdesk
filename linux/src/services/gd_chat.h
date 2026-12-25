#pragma once

#include "gd_services.h"

/* The service "chat" (icm/docs/nearby-services.md, C4): short texts between two devices, kept in
 * <config>/chat and sent again until the other side has acknowledged them. gd_services registers
 * it when this module is linked in. */

typedef struct gd_chat gd_chat_t;

/* Reads the history and adds itself to the registry, which stops and frees it. NULL on failure. */
gd_chat_t *gd_chat_new(gd_services_t *s, tr_nearby_trust_t *trust);
/* Registers with the nearby engine; channels may come from here on. */
void gd_chat_serve(gd_chat_t *c);
/* The owner answered "Block" to a chat request of this stranger. */
void gd_chat_block(gd_chat_t *c, const char *device_id, const char *name);
/* The device list may have changed: what waits for a device that appeared is sent. */
void gd_chat_devices_changed(gd_chat_t *c);
