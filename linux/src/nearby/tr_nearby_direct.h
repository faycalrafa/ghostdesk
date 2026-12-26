#pragma once

#include "tr_nearby.h"

/* The route over a temporary direct Wi-Fi network, and what the service "link" needs of the
 * engine for it. */

/* "link", "folder", ...: what the channel carries. */
const char *tr_nearby_channel_service(const tr_nearby_channel_t *c);

/* Asks for a fast route to a device that is only there over Bluetooth; blocks until it is decided. */
bool tr_nearby_try_fast(tr_nearby_t *n, const char *device_id);

/* A thread the engine waits for when it stops; `fn` ends with tr_nearby_service_done(). */
bool tr_nearby_service_spawn(tr_nearby_t *n, void *(*fn)(void *), void *arg);
void tr_nearby_service_done(tr_nearby_t *n);
/* Readable once the engine is stopping. */
int tr_nearby_stop_fd(const tr_nearby_t *n);

/* Dials `ip`:`port` and, when the device with `id` answers there, lists it with a direct route.
 * `own_ip`, unless NULL, receives our address on that network. */
bool tr_nearby_direct_add(tr_nearby_t *n, const char *id, const char *name, const char *type, const char *ip,
                          uint16_t port, char own_ip[46]);
void tr_nearby_direct_drop(tr_nearby_t *n, const char *id);
/* A file transfer, shared folder, sound, camera, cast or screen request with the device runs on a
 * route that is not Bluetooth. */
bool tr_nearby_direct_busy(tr_nearby_t *n, const char *id);
