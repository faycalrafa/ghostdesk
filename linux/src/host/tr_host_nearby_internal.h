#pragma once

/* Shared by tr_host_nearby.c, tr_host_nearby_pair.c and tr_host_nearby_access.c only. */

#include "nearby/tr_nearby.h"
#include "nearby/tr_nearby_menu.h"
#include "nearby/tr_nearby_notify.h"
#include "services/gd_services.h"
#include "tailhttp/tailhttp.h"
#include "tr_json.h"

#include <pthread.h>
#include <stdbool.h>

struct tr_host_nearby {
    struct tr_host *host; /* never changes while anything runs */
    tr_nearby_trust_t *trust; /* never changes while anything runs */
    pthread_mutex_t mu;       /* guards the pointers below while starting and stopping */
    tr_nearby_t *n;
    tr_nearby_notify_t *notify;
    tr_nearby_menu_t *menu;
    gd_services_t *services; /* set before the struct is used by requests */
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
void tr_host_nearby_on_passkey_pause(void *user);
void tr_host_nearby_on_unpaired(void *user, const char *device_id);
bool tr_host_nearby_grant(void *user, const tr_nearby_access_ask_t *ask, tr_nearby_access_grant_t *out);
void tr_host_nearby_on_access(void *user, const tr_nearby_access_t *access);
void tr_host_nearby_on_access_answer(void *user, const char *access_id, bool accept);
void tr_host_nearby_on_prompts(void *user);
void tr_host_nearby_on_prompt_answer(void *user, const char *prompt_id, bool accept);
bool tr_host_nearby_on_unpair(void *user, const char *device_id);
bool tr_host_nearby_on_stranger(void *user, const char *device_id, const char *peer_user);

/* Adds who may ask and the paired devices; the account and the requests to control. */
void tr_host_nearby_list_pairing(struct tr_host_nearby *h, tr_jb_t *jb);
void tr_host_nearby_list_access(struct tr_host_nearby *h, tr_jb_t *jb);
void tr_host_nearby_handle_account(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body);
void tr_host_nearby_handle_connect(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body);
void tr_host_nearby_handle_access_answer(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body);
void tr_host_nearby_handle_access_cancel(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tr_jv_t *body);
/* Handles a POST to /api/nearby/<action>. False when there is no such action here. The body,
 * which may hold a passkey, is wiped before this returns true. */
bool tr_host_nearby_pair_route(struct tr_host_nearby *h, tailhttp_conn_t *conn, const tailhttp_req_t *req,
                               const char *action);
