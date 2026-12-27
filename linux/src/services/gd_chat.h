#pragma once

#include "gd_services.h"
#include "gd_walkie.h"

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
/* What the walkie-talkie asks and tells for a live talk from a chat. */
gd_walkie_people_t gd_chat_people(gd_chat_t *c);
/* A small file of a message, read whole; false when it is not here, else what `fn` says. No lock is
 * held while `fn` runs. */
bool gd_chat_media_read(gd_chat_t *c, const char *contact, const char *message, gd_chat_media_fn fn, void *user);
/* Hooks into the node and starts the thread that hands it what waits too long (gd_chat_mail.c).
 * Once both are made and served; the thread ends with the engine. */
struct gd_node;
void gd_chat_mail_start(gd_chat_t *c, struct gd_node *node);
/* Messages that no node keeps go through the relays too (R8 step 3). After gd_chat_mail_start(). */
struct gd_net;
void gd_chat_mail_net(gd_chat_t *c, struct gd_net *net);
/* The device list may have changed: what waits for a device that appeared is sent. */
void gd_chat_devices_changed(gd_chat_t *c);
