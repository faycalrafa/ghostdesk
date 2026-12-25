#pragma once

/* Shared by tr_host_nearby.c and tr_host_nearby_pair.c only. */

#include "nearby/tr_nearby.h"
#include "nearby/tr_nearby_menu.h"
#include "nearby/tr_nearby_notify.h"
#include "tailhttp/tailhttp.h"
#include "tr_json.h"

#include <pthread.h>
#include <stdbool.h>

struct tr_host_nearby {
    tr_nearby_trust_t *trust; /* never changes while anything runs */
    pthread_mutex_t mu;       /* guards the pointers below while starting and stopping */
    tr_nearby_t *n;
    tr_nearby_notify_t *notify;
    tr_nearby_menu_t *menu;
};

#define TR_HOST_NEARBY_GONE "That device is no longer nearby."

/* Tells the menu what the list of devices is now. */
void tr_host_nearby_refresh(struct tr_host_nearby *h);
void tr_host_nearby_send_built(tailhttp_conn_t *conn, tr_jb_t *jb);
/* {} */
void tr_host_nearby_send_ok(tailhttp_conn_t *conn);
void tr_host_nearby_kv_code(tr_jb_t *jb, const char *id);

/* Callbacks of tr_nearby and of the notifications; `user` is the struct above. */
void tr_host_nearby_on_pairing(void *user, const tr_nearby_pairing_t *p);
void tr_host_nearby_on_pair_answer(void *user, const char *pairing_id, bool match);
void tr_host_nearby_on_passkey_pause(void *user);
bool tr_host_nearby_on_unpair(void *user, const char *device_id);

/* Adds who may ask, whether there is a passkey, the paired devices and the pairing. */
void tr_host_nearby_list_pairing(struct tr_host_nearby *h, tr_jb_t *jb);
/* Handles a POST to /api/nearby/<action>. False when there is no such action here. The body,
 * which may hold a passkey, is wiped before this returns true. */
bool tr_host_nearby_pair_route(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tailhttp_req_t *req,
                               const char *action);
