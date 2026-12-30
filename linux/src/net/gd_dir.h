#pragma once

/* Directory client for master servers, relays and caching nodes (contract R16). */

#include "nearby/tr_nearby.h"
#include "tr_json.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct gd_dir gd_dir_t;
typedef struct gd_net gd_net_t;

#define GD_DIR_MAX_NODES 8
#define GD_DIR_LISTENERS 4
#define GD_DIR_CAP_STUN 1u
#define GD_DIR_CAP_TURN 2u
#define GD_DIR_CAP_CACHE 4u

typedef struct {
    char id[33];
    char endpoint[32]; /* "ip:port", or "" for cache-only */
    char region[33];
    unsigned caps; /* GD_DIR_CAP_* bitmask */
    uint32_t load;
    int score; /* 0..100 reliability */
    int rtt;   /* median ms, or -1 if no answer */
} gd_dir_node_t;

typedef enum {
    GD_DIR_OFF = 0,
    GD_DIR_LOOKING = 1,
    GD_DIR_READY = 2,
    GD_DIR_NONE = 3,
} gd_dir_status_t;

typedef void (*gd_dir_msg_fn)(void *user, const char *type, const tr_jv_t *msg, const char *raw, size_t len);

gd_dir_t *gd_dir_new(gd_net_t *net, tr_nearby_t *n, void (*changed)(void *user), void *user);
void gd_dir_free(gd_dir_t *d);
void gd_dir_wake(gd_dir_t *d);
void gd_dir_network_changed(gd_dir_t *d);
void gd_dir_state(gd_dir_t *d, tr_jb_t *jb);

gd_dir_status_t gd_dir_status(gd_dir_t *d);
size_t gd_dir_relays(gd_dir_t *d, gd_dir_node_t out[GD_DIR_MAX_NODES]);
size_t gd_dir_caches(gd_dir_t *d, gd_dir_node_t out[GD_DIR_MAX_NODES]);
bool gd_dir_send(gd_dir_t *d, const char *json, size_t len);
size_t gd_dir_queue_room(gd_dir_t *d); /* how many messages gd_dir_send() takes now */
bool gd_dir_listen(gd_dir_t *d, gd_dir_msg_fn fn, void *user);
bool gd_dir_source(gd_dir_t *d, char id[33], char region[33]);
bool gd_dir_masters_known(const gd_dir_t *d);
struct gd_servers *gd_dir_servers(gd_dir_t *d);
struct gd_posts *gd_dir_posts(gd_dir_t *d);
bool gd_dir_any_server_open(gd_dir_t *d);
bool gd_dir_post(gd_dir_t *d, const uint8_t to[32], const uint8_t *data, size_t len);
bool gd_dir_send_to(gd_dir_t *d, const char *signal_url, const char *json, size_t len);
void gd_dir_reload_masters(gd_dir_t *d);

#ifdef TR_NEARBY_TEST_HOOKS
void gd_dir_test_enable(gd_dir_t *d);
void gd_dir_test_feed(gd_dir_t *d, const char *json, size_t len); /* NULL: drop connection */
size_t gd_dir_test_sent(gd_dir_t *d, char *out, size_t cap);
#endif

#ifdef GD_DIR_INTERNAL
#include "gd_login.h"
#include "gd_masters.h"
#include "gd_posts.h"
#include "gd_servers.h"
#include "lo_reach.h"
#include "nearby/tr_nearby_identity.h"

#include <pthread.h>
#include <stdatomic.h>

#define GD_DIR_OUTQ 32
#define GD_DIR_MSG_MAX 65536
#define GD_DIR_FETCH_URL "https://raw.githubusercontent.com/faycalrafa/ghostdesk/main/relay/masters.json"

typedef struct {
    gd_dir_node_t node;
    lo_addr_t addr;
} gd_dir_cand_t;

typedef struct {
    bool active;
    int64_t next_try_ms;
    int tries_sent;
    gd_dir_cand_t relays[GD_DIR_MAX_NODES], caches[GD_DIR_MAX_NODES];
    lo_rank_t rrank[GD_DIR_MAX_NODES], crank[GD_DIR_MAX_NODES];
    size_t relay_n, cache_n;
} gd_dir_probe_t;

typedef struct {
    char *data;
    size_t len;
} gd_dir_buf_t;

typedef struct {
    gd_dir_msg_fn fn;
    void *user;
} gd_dir_listener_t;

typedef enum {
    DIR_PH_IDLE = 0,
    DIR_PH_HEALTH,
    DIR_PH_WS,
    DIR_PH_HELLO,
    DIR_PH_PROVE,
    DIR_PH_READY,
    DIR_PH_WAIT,
} gd_dir_phase_t;

struct gd_dir {
    gd_net_t *net;
    tr_nearby_t *n;
    void (*changed)(void *user);
    void *user;
    int wake_fd;
    int udp;

    atomic_bool net_changed;
#ifdef TR_NEARBY_TEST_HOOKS
    atomic_bool test_mode;
    gd_dir_buf_t test_in[GD_DIR_OUTQ], test_sent[GD_DIR_OUTQ];
    size_t test_in_head, test_in_tail, test_sent_head, test_sent_tail;
    bool test_drop;
#endif

    pthread_mutex_t mu;
    gd_dir_status_t status;
    gd_masters_t masters;
    bool master_up[GD_MASTERS_MAX];
    size_t cur_idx;
    char source_id[33], source_url[256], source_region[33];
    bool source_open;
    int64_t dir_at_ms;
    gd_dir_node_t relays[GD_DIR_MAX_NODES], caches[GD_DIR_MAX_NODES];
    size_t relay_count, cache_count;
    bool dirty;

    gd_dir_listener_t listeners[GD_DIR_LISTENERS];
    size_t listener_count;
    gd_dir_buf_t outq[GD_DIR_OUTQ];
    size_t out_head, out_tail;

    /* Owned by the directory thread */
    gd_dir_phase_t phase;
    struct gd_get *health, *fetch, *prefer_get;
    size_t prefer_idx;
    struct gd_net_ws *ws;
    bool ws_open_seen, placed;
    int64_t phase_ms, heard_ms, ping_ms, dir_req_ms, retry_ms, delay_ms;
    int64_t fetch_ms, fetch_next_ms, prefer_ms, ready_ms;
    double lat, lon;
    char tz_region[33];
    gd_dir_probe_t probe;
    struct gd_dir_jobs *jobs;
    struct gd_dir_check *check;
    struct gd_dir_turn *turn;
    gd_servers_t *servers;
    gd_posts_t *posts;
    gd_login_t login;
    bool listen_sent;
};

/* gd_dir.c */
bool gd_dir_send_raw(struct gd_dir *d, const char *json, size_t len);
void gd_dir_queue_changed(struct gd_dir *d);

/* gd_dir_page.c */
void gd_dir_q_free(gd_dir_buf_t *q, size_t *head, size_t *tail);
bool gd_dir_q_push(gd_dir_buf_t *q, size_t *head, size_t *tail, const char *data, size_t len);
void gd_dir_send_prove(struct gd_dir *d, const char *nonce);
void gd_dir_handle_welcome(struct gd_dir *d, const tr_jv_t *v, int64_t now_ms, int64_t prefer_ms);
void gd_dir_flush_changed(struct gd_dir *d);
void gd_dir_set_status(struct gd_dir *d, gd_dir_status_t st);

/* gd_dir_list.c */
void gd_dir_place_load(struct gd_dir *d);
void gd_dir_send_directory(struct gd_dir *d);
void gd_dir_on_directory(struct gd_dir *d, const tr_jv_t *msg, int64_t now_ms);
void gd_dir_on_probe_ok(struct gd_dir *d, const tr_jv_t *msg, int64_t now_ms);
void gd_dir_udp_read(struct gd_dir *d, int64_t now_ms);
void gd_dir_probe_tick(struct gd_dir *d, int64_t now_ms);
void gd_dir_probe_clear(struct gd_dir *d);
void gd_dir_list_reset(struct gd_dir *d);
#endif
