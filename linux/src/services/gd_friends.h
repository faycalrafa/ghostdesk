#pragma once

#include "gd_services.h"

/* What the hub shows and does about friends and requests (R4 in icm/docs/reach.md). The store and
 * the service `friend` are in nearby/. gd_services starts it; safe from any thread. */

typedef struct gd_friends gd_friends_t;

/* `revoke` ends what a device may do once its friend may no longer control this computer. */
gd_friends_t *gd_friends_new(gd_services_t *s, void (*revoke)(gd_services_t *s, const char *device_id));
/* After the nearby engine stopped. */
void gd_friends_free(gd_friends_t *f);
/* The devices or the friends changed: tells what waits, and shows the requests. */
void gd_friends_changed(gd_friends_t *f);
/* The arrays "friends", "asked" and "asks" of the state; `devices` are those listed now. */
void gd_friends_state(gd_friends_t *f, tr_jb_t *jb, const tr_nearby_device_t *devices, size_t count);
/* "person" and "ask" of one device of the state. */
void gd_friends_device(gd_friends_t *f, tr_jb_t *jb, const char *device_id);
/* POST /api/hub/friend; the HTTP status, with a sentence in `err` unless 200. */
int gd_friends_action(gd_friends_t *f, const tr_jv_t *body, char *err, size_t err_cap);
