#pragma once

#include "gd_chat.h"

/* The service "sync": one person key, one card and one chat history on all of the owner's devices.
 * gd_services starts it together with the chat when this module is linked in. */

typedef struct gd_sync gd_sync_t;

/* NULL on failure. `chat` must outlive it. */
gd_sync_t *gd_sync_new(gd_services_t *s, tr_nearby_trust_t *trust, gd_chat_t *chat);
/* Registers with the nearby engine; channels may come from here on. */
void gd_sync_serve(gd_sync_t *s);
/* The devices, the person or the chat may have changed: what is new goes to the own devices in
 * reach. Without the chat's lock. */
void gd_sync_changed(gd_sync_t *s);
/* After the nearby engine and the chat stopped. */
void gd_sync_free(gd_sync_t *s);
