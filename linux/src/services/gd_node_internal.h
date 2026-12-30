#pragma once

#define TR_NEARBY_INTERNAL
#include "gd_node.h"
#include "gd_node_check.h"

#include "nearby/tr_nearby.h"
#include "nearby/tr_reach.h"
#include "tr_json.h"

#include <pthread.h>

#define NODE_LINKS 32
#define NODE_PEERS 128
#define NODE_GIVES 64
#define NODE_GIVE_NODES 3
#define NODE_REG_MAX 512
#define NODE_SEEN_MAX 128
#define NODE_LOG_LINES 100
#define NODE_DATA 0x90
#define NODE_CHUNK 65536u
#define NODE_CLAIM_MS 30000
#define NODE_RETRY_MS 60000
#define NODE_REG_MS (10 * 60 * 1000)

typedef struct {
    char dir[768];
    char *lines[NODE_LOG_LINES]; /* the newest, oldest first */
    size_t count;
} gd_node_log_t;

typedef struct {
    char id[TR_NEARBY_ID_LEN + 1]; /* empty: free */
    char name[64];
    bool node, online, greeted, opening;
    int rank; /* tr_nearby_relation_t */
    uint64_t told; /* the store's revision that it was told */
    int64_t next_ms, delay_ms;
} node_peer_t;

typedef struct {
    tr_nearby_channel_t *ch; /* NULL: free */
    char device[TR_NEARBY_ID_LEN + 1], giver[TR_NEARBY_ID_LEN + 1];
    int rel;
    bool node, registered;
    /* a `put` coming in */
    gd_node_job_t *rx;
    uint8_t *rx_data;
    size_t rx_got;
    /* our `put` that waits for its answer */
    char tx[GD_NODE_JOB_LEN + 1];
    int64_t tx_ms;
} node_link_t;

typedef struct {
    gd_node_job_t head;
    uint8_t *data; /* NULL: free */
    char asked[NODE_GIVE_NODES][TR_NEARBY_ID_LEN + 1];
    bool sent[NODE_GIVE_NODES];
} node_give_t;

typedef struct {
    tr_reach_peer_t peer;
    char ep[64];
    int64_t at_ms;
} node_reg_t;

/* A kept job on its way to a master, in parts as the connection takes them. */
#define NODE_FETCHES 8
typedef struct {
    char job[GD_NODE_JOB_LEN + 1];
    int64_t req;
    uint8_t *data;
    size_t len, off, part;
} node_fetch_t;

struct gd_node {
    gd_services_t *services;
    tr_nearby_t *n;
    pthread_mutex_t mu; /* guards what follows; the engine's lock is never held on the way in */
    bool on, relay, dirty;
    int limit; /* MiB: 50, 200 or 1000 */
    int month_gb; /* GB: 50, 200 or 500 */
    char month_ym[8];
    uint64_t month_bytes;
    int64_t month_save_ms;
    char dir[768];
    gd_node_store_t *store;
    gd_node_log_t log;
    node_peer_t peers[NODE_PEERS];
    node_link_t links[NODE_LINKS];
    node_give_t gives[NODE_GIVES];
    node_reg_t seen[NODE_SEEN_MAX]; /* who may be listed to everyone, seen here */
    node_reg_t *reg;                /* what other nodes saw, NODE_REG_MAX */
    gd_node_receive_fn receive;
    gd_node_event_fn kept, done;
    void *user;
    /* Check state and optional managed edge child */
    bool check_running, check_done, check_auto_pending;
    size_t check_count;
    gd_check_item_t check_items[GD_CHECK_ITEMS];
    gd_check_result_t check;
    int64_t check_manual_ms, start_ms, wan_applied_check_at;
    char wan_ip_seen[64];
    int64_t wan_ip_change_ms;
    bool wan_listening, wan_registered, wan_reg_dirty;
    bool listed_relay, listed_cache;
    int listed_score; /* -1: null */
    uint8_t wan_scores[10];
    size_t wan_scores_n, wan_scores_idx;
    int64_t wan_hb_ms, wan_evicted_relay_ms, wan_evicted_cache_ms;
    struct gd_edge *edge;
    uint16_t edge_port;
    char edge_ip[64], edge_secret[65];
    bool edge_ready, edge_died;
    uint16_t edge_extra[2]; /* opened for a check, 0: not yet */
    int edge_allocs;
    int64_t edge_retry_ms, edge_delay_ms, edge_deaths[3];
    size_t edge_death_idx;
    /* Pending challenge and stored challenge block */
    bool chal_active, chal_seen, chal_has_sha;
    char chal_id[17], chal_txn[25], chal_sha[65], chal_block_id[17];
    int64_t chal_deadline_ms;
    uint8_t *chal_block;
    size_t chal_block_len;
    /* Pending store from a master */
    gd_node_job_t *wan_rx;
    uint8_t *wan_rx_data;
    size_t wan_rx_got;
    int wan_rx_next_n;
    bool wan_rx_bad;
    char wan_rx_reject[16];
    int64_t wan_rx_ms;
    struct gd_traffic_state *traffic;
    node_fetch_t fetches[NODE_FETCHES];
};

/* gd_node_fetch.c, the last two with `mu` held */
struct gd_dir;
#define GD_NODE_FETCH_CHUNK 32768u
void gd_node_fetch_start(gd_node_t *n, struct gd_dir *d, const tr_jv_t *msg);
void gd_node_fetch_pump(gd_node_t *n, struct gd_dir *d);
void gd_node_fetch_clear(gd_node_t *n);

/* gd_node_traffic.c */
typedef struct {
    uint64_t id;
    char kind[12], peer[33], other[33], via[16], link[64], status[16];
    uint64_t in_bytes, out_bytes;
    int64_t since_ms, until_ms;
} gd_traffic_t;
void gd_node_traffic_job(gd_node_t *n, const char *kind, const char *peer, const char *other, const char *via,
                         const char *link, uint64_t in_bytes, uint64_t out_bytes, const char *status);
void gd_node_traffic_stats(gd_node_t *n, const tr_jv_t *msg);
void gd_node_traffic_json(gd_node_t *n, tr_jb_t *out);
void gd_node_traffic_free(gd_node_t *n);

/* gd_node_log.c */
void gd_node_log_open(gd_node_log_t *l, const char *dir);
void gd_node_log_close(gd_node_log_t *l);
void gd_node_log_json(const gd_node_log_t *l, int64_t before, tr_jb_t *jb);
void gd_node_log(gd_node_log_t *l, const char *ev, const char *job, const char *device, const char *why,
                 int64_t size);

/* gd_node.c */
int64_t gd_node_wall_ms(void);
void gd_node_gone(void *user, const gd_node_job_t *job, const char *why); /* with `mu` held */
bool gd_node_set(gd_node_t *n, bool on, bool relay, int limit, int month_gb); /* with `mu` held */
void gd_node_usage_roll(gd_node_t *n);                                    /* with `mu` held */
void gd_node_usage_save(const char *dir, const char *ym, uint64_t bytes);

/* gd_node_wan.c */
void gd_node_wan_attach(gd_node_t *n);
void gd_node_wan_tick(gd_node_t *n);
void gd_node_wan_stop(gd_node_t *n);
void gd_node_wan_done(gd_node_t *n, const char *job, const char *by);
void gd_node_wan_apply_check(gd_node_t *n); /* with `mu` held */
void gd_node_wan_on_msg(void *user, const char *type, const tr_jv_t *msg, const char *raw, size_t len);

/* gd_node_take.c, all with `mu` held; gd_node_take_end() lets it go for the hook */
typedef struct {
    char job[GD_NODE_JOB_LEN + 1], by[TR_NEARBY_ID_LEN + 1];
} node_ended_t;
void gd_node_drop_rx(node_link_t *l);
void gd_node_take_put(node_link_t *l, const tr_jv_t *m);
void gd_node_take_end(gd_node_t *n, tr_nearby_channel_t *ch, node_link_t *l, const char *job);
/* These two return how many jobs ended (at most 200), for the hook. */
size_t gd_node_take_done(gd_node_t *n, node_link_t *l, const tr_jv_t *list, node_ended_t *ended);
size_t gd_node_take_have(gd_node_t *n, node_link_t *l, const tr_jv_t *m, node_ended_t *ended);
void gd_node_take_get(gd_node_t *n, node_link_t *l, const char *job);

/* gd_node_peers.c */
void gd_node_pump_locked(gd_node_t *n, node_link_t *l);
void gd_node_pump_all_locked(gd_node_t *n);
void gd_node_send_done_locked(node_link_t *l, const gd_node_done_t *d);
void gd_node_done_json(tr_jb_t *jb, const gd_node_done_t *d);
void gd_node_take_reg_locked(gd_node_t *n, const tr_jv_t *list);
node_reg_t *gd_node_slot(node_reg_t *list, size_t count, const char *id);
gd_node_job_t *gd_node_for_device(gd_node_t *n, const char *device);
node_give_t *gd_node_give_for(gd_node_t *n, const char *device, bool **sent);
void gd_node_assign_gives(gd_node_t *n);

/* gd_node_tick.c */
void *gd_node_tick(void *arg);

/* gd_node_page.c */
bool gd_node_chore_allowed(const gd_check_result_t *r, bool relay);
const char *gd_node_chore_fail_id(const gd_check_result_t *r, bool relay);
const char *gd_node_reason_text(const char *id);
void gd_node_state(void *self, tr_jb_t *jb);
int gd_node_action(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
