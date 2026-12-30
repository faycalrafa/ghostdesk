#pragma once

/* User-added and friend-named servers (servers.json, R22/R23), ordering, `people_set` and admin calls. */

#include "gd_masters.h"
#include "nearby/tr_nearby.h"
#include "tr_json.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GD_SERVERS_MAX 8
#define GD_SERVER_CODE_MAX 64
#define GD_SERVER_RETRY_MS (3600LL * 1000)
#define GD_PEOPLE_EVERY_MS 10000

typedef struct {
    char id[33];
    char signal_url[256];
    char api_url[256];
    char region[33];
    char by[33]; /* "" = owner-added, else person id */
    char code[GD_SERVER_CODE_MAX + 1];
    bool friends;
} gd_server_entry_t;

typedef struct gd_servers gd_servers_t;

/* Reads servers.json into `out` without creating state (used by gd_masters_load). */
size_t gd_servers_read_file(gd_server_entry_t out[GD_SERVERS_MAX]);
/* Parses `lightsout://server?v=1&u=<wss>&c=<code>`. Rejects private hosts unless test build. */
bool gd_servers_parse_link(const char *link, gd_server_entry_t *out);
/* The id that we sign for this server (R22): made from the host we connect to and nothing else, so that
 * nobody who names a server can have us sign for another one. */
void gd_servers_id(const char *signal_url, char out[33]);
bool gd_servers_host_private(const char *url);

gd_servers_t *gd_servers_new(tr_nearby_t *n, tr_nearby_trust_t *trust, void (*changed)(void *user), void *user);
void gd_servers_free(gd_servers_t *s);

/* Prepends owner-added then friend-named servers before `base` into `out` (deduped, max GD_MASTERS_MAX). */
void gd_servers_order(gd_servers_t *s, const gd_masters_t *base, gd_masters_t *out);
bool gd_servers_code(gd_servers_t *s, const char *signal_url, char out[GD_SERVER_CODE_MAX + 1]);
bool gd_servers_is_private(gd_servers_t *s, const char *signal_url, int64_t now_ms);
void gd_servers_mark_private(gd_servers_t *s, const char *signal_url, int64_t now_ms);
void gd_servers_on_welcome(gd_servers_t *s, const char *signal_url, const char *role, const char *region);
void gd_servers_on_down(gd_servers_t *s, const char *signal_url);
void gd_servers_on_msg(gd_servers_t *s, const char *signal_url, const char *type, const tr_jv_t *msg,
                       const char *raw, size_t len);
/* True when `out` holds a `people_set` message to send to `signal_url` now (at most once in 10 s). */
bool gd_servers_take_people_set(gd_servers_t *s, const char *signal_url, int64_t now_ms,
                                char *out, size_t cap, size_t *out_len);
void gd_servers_prune_friends(gd_servers_t *s);
void gd_servers_state(gd_servers_t *s, tr_jb_t *jb);
bool gd_servers_find_url(gd_servers_t *s, const char *id, char out_url[256]);
bool gd_servers_has_change(gd_servers_t *s); /* clears flag */

/* Page actions (returns HTTP status). `send_to` sends a command JSON to an open connection for `signal_url`. */
typedef bool (*gd_servers_send_fn)(void *user, const char *signal_url, const char *json, size_t len);
int gd_servers_add(gd_servers_t *s, const char *link, tr_jb_t *out, char *err, size_t cap);
int gd_servers_remove(gd_servers_t *s, const char *id, char *err, size_t cap);
int gd_servers_set_friends(gd_servers_t *s, const char *id, bool on, char *err, size_t cap);
int gd_servers_cmd(gd_servers_t *s, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap,
                   gd_servers_send_fn send_to, void *send_user);

/* Defined in tr_nearby_friend_service.c to exchange up to 2 shared servers in `friend` card messages. */
typedef size_t (*tr_friend_servers_get_fn)(void *user, char (*out_id)[33], char (*out_sig)[256],
                                           char (*out_api)[256], char (*out_reg)[33], size_t max);
typedef void (*tr_friend_servers_got_fn)(void *user, const char *person_id, const tr_jv_t *servers);
void tr_nearby_friend_servers_hook(tr_nearby_t *n, tr_friend_servers_get_fn get,
                                   tr_friend_servers_got_fn got, void *user);

/* Defined in gd_net_send.c (no gd_net.h changes needed). */
struct gd_net;
bool gd_net_own_key(struct gd_net *net, uint8_t out[32]);
void gd_net_heard_posted(struct gd_net *net, const uint8_t *data, size_t len);
