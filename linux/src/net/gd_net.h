#pragma once

/* Reached over the Internet (contracts R6, R8 step 3, R3 (c); icm/docs/reach.md). Nothing is sent
 * while the switch is off. gd_net.c: the switch, the one thread, the UDP socket, publishing, state
 * and actions; gd_net_people.c: whom to look for, knocks, meetings, streams and mail; gd_net_ws.c:
 * the relays' WebSocket and name lookups. Uses `nearby/`, `shared/` and `util/`, never `services/`. */

#include "nearby/tr_nearby.h"
#include "tr_json.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct gd_net gd_net_t;
typedef struct gd_dir gd_dir_t;

/* The largest sealed job that goes through a relay (R8). */
#define GD_NET_MAIL_MAX (45 * 1024 - 41 - 65)
#define GD_NET_WRITERS_MAX 16

/* A sealed job that came through a relay. True when it is taken: `writers` then gets the devices of
 * who wrote it and `done` the object that tells them. */
typedef bool (*gd_net_mail_fn)(void *user, const char *job, const uint8_t *data, size_t len,
                               char (*writers)[TR_NEARBY_ID_LEN + 1], size_t *count, tr_jb_t *done);
/* Such a `done` object that came back. */
typedef void (*gd_net_done_fn)(void *user, const tr_jv_t *done);

/* `n` and `trust` must outlive it. `changed` is called without a lock when the state is new. */
gd_net_t *gd_net_new(tr_nearby_t *n, tr_nearby_trust_t *trust, void (*changed)(void *user), void *user);
/* After the nearby engine stopped. */
void gd_net_free(gd_net_t *net);
void gd_net_state(void *self, tr_jb_t *jb);
/* "set" {on?, relays?}, "find" {user, code}, "code" and "open" {text} (R13); returns the HTTP status. */
int gd_net_action(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
void gd_net_hooks(gd_net_t *net, gd_net_mail_fn mail, gd_net_done_fn done, void *user);

/* The switch is on and this computer has an account. */
bool gd_net_on(gd_net_t *net);
gd_dir_t *gd_net_dir(gd_net_t *net);
/* This computer's outside IPv4 and port as STUN reported them. */
bool gd_net_outside(gd_net_t *net, uint8_t ip[4], uint16_t *port);
/* Something waits for this device or person: knock. False when it cannot be looked for. */
bool gd_net_want(gd_net_t *net, const char *id);
/* Sends a sealed job to these devices through the relays. False when none can be written to now. */
bool gd_net_mail(gd_net_t *net, const char *job, const char (*devices)[TR_NEARBY_ID_LEN + 1], size_t count,
                 const uint8_t *data, size_t len);

/* The address found by met() of a living Internet link with this device. */
bool gd_net_way(gd_net_t *net, const char *id, char addr[32], int64_t *since_ms);
/* The relay way of a living link with this device: "udp", "443", or "". */
void gd_net_way_relay(gd_net_t *net, const char *id, char relay[16]);

/* "wss://host[:port][/path]" */
bool gd_net_relay_url(const char *url);

#ifdef GD_NET_INTERNAL
#include "lo_reach.h"
#include "nearby/tr_nearby_identity.h"

#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>

#define NET_RELAYS 4
#define NET_RELAY_LIST 8
#define NET_URL_CAP 256
#define NET_TARGETS 96
#define NET_LINKS 16
#define NET_LOOKUPS 6
#define NET_SERVERS 8
#define NET_QUEUE 16
#define NET_BUF 16384
#define NET_KNOCKED 16
#define NET_KNOCKED_MS 120000
#define NET_RESEND_MS 4000 /* a knock that nobody answered */

/* ---- gd_net_ws.c ---- */

/* A name looked up on a thread of its own, so that turning off never waits for it. */
typedef struct gd_net_name gd_net_name_t;
gd_net_name_t *gd_net_name_start(const char *host, uint16_t port);
/* 1: `out` is set; 0: not yet; -1: there is none. */
int gd_net_name_get(gd_net_name_t *name, struct sockaddr_in *out);
void gd_net_name_drop(gd_net_name_t *name);

typedef struct gd_net_ws gd_net_ws_t;
typedef void (*gd_net_ws_fn)(void *user, gd_net_ws_t *w, const char *text, size_t len); /* text NULL: now open */
typedef void (*gd_net_ws_data_fn)(void *user, gd_net_ws_t *w, uint8_t opcode, const uint8_t *data, size_t len);
gd_net_ws_t *gd_net_ws_new(const char *url, gd_net_ws_fn fn, void *user);
gd_net_ws_t *gd_net_ws_new_data(const char *url, gd_net_ws_data_fn fn, void *user);
void gd_net_ws_free(gd_net_ws_t *w);
/* Fills `p` (fd -1 for none). */
void gd_net_ws_poll(const gd_net_ws_t *w, struct pollfd *p);
/* Connects, reads, writes and tries again, 5 s doubling to 10 min. */
void gd_net_ws_step(gd_net_ws_t *w, short revents, int64_t now_ms);
/* The network changed: connect anew at once. */
void gd_net_ws_again(gd_net_ws_t *w);
bool gd_net_ws_open(const gd_net_ws_t *w);
/* Pings now: one that broke without a word shows it, and connects again. */
void gd_net_ws_check(gd_net_ws_t *w);
bool gd_net_ws_send(gd_net_ws_t *w, const char *text, size_t len);
bool gd_net_ws_send_data(gd_net_ws_t *w, const uint8_t *data, size_t len);
size_t gd_net_ws_room(const gd_net_ws_t *w);

/* ---- shared by gd_net.c and gd_net_people.c ---- */

enum { NET_OWN, NET_FRIEND, NET_ASKS, NET_FIND };

/* Somebody to look for. A slot stays while a DHT lookup points at it. */
typedef struct {
    struct gd_net *net;
    bool used, present, looking, node, has_record;
    int kind;
    char id[TR_NEARBY_ID_LEN + 1], person[TR_NEARBY_ID_LEN + 1]; /* id empty: a search, not known yet */
    char code[17], user[TR_NEARBY_USER_CAP], name[64];          /* user: folded */
    lo_find_t keys;
    lo_addr_t ep[LO_EP_MAX];
    int ep_count;
    int64_t lookup_ms, wanted_ms, knock_ms, delay_ms, relay_wait_ms; /* monotonic; wanted_ms: until then */
    bool relay_wait;
    int found;            /* a search: 0 looking, 1 found, -1 nobody */
    int64_t answered_ms;  /* a search: when "here" came; also when it ends */
} net_target_t;

/* A meeting with one device, and then the stream to it. */
typedef struct {
    struct gd_net *net;
    bool used, knocker, handed, dead, peer_many, want_way, way_relay; /* way_relay: tell again once a relay is ready */
    int meets; /* meetings that still call back */
    uint8_t n[8];
    lo_addr_t ep[LO_EP_MAX];
    int ep_count;
    lo_addr_t found;
    bool has_found;
    char id[TR_NEARBY_ID_LEN + 1], name[64], user[TR_NEARBY_USER_CAP];
    lo_stream_t *stream;
    int fd, engine_fd; /* our end of the socket pair, and the one not yet handed over */
    uint8_t out[NET_BUF], in[NET_BUF]; /* stream to socket, socket to stream */
    size_t out_at, out_len, in_at, in_len;
    int64_t made_ms, resend_ms, close_ms, way_ms;
    int64_t here_ms; /* a knock came: answered then at the latest, or once our relay is ready; 0: done */
    bool plain;      /* our knock had no relay's address yet */
    bool answered; /* "here" came */
} net_link_t;

enum { NET_RELAY_OFF = 0, NET_RELAY_READY = 1, NET_RELAY_LOST = 2, NET_RELAY_REFUSED = 3 };

typedef struct {
    int state, slot, tun_slot, pending_drop, pending_tunnel, pending_udp, udp_unanswered;
    bool wanted, tunnel, need_other, hunt, tun_open; /* hunt: the same relay is tried again, another would do */
    int fails; /* in a row */
    int64_t last_use_ms, udp_retry_ms, cred_ask_ms, retry_ms, ready_ms, till;
    char why[16];
    lo_relay_t cfg[LO_RELAY_SLOTS];
    char wss[LO_RELAY_SLOTS][NET_URL_CAP];
    bool have[LO_RELAY_SLOTS];
    gd_net_ws_t *tun_ws;
    uint8_t tun_q[8][1500];
    size_t tun_qlen[8], tun_qn;
} net_relay_t;

/* What goes to the relays, or what a relay brought for the chat. */
typedef struct {
    int kind; /* out: the Nostr kind, 0 free; in: 'J' or 'D' */
    uint8_t to[32];
    uint8_t *data;
    size_t len;
    char job[65];
    int64_t made_ms;
} net_item_t;

struct gd_net {
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    void (*changed)(void *user);
    void *user;
    gd_net_mail_fn mail;
    gd_net_done_fn done;
    void *hook_user;
    int wake_fd;

    pthread_mutex_t mu; /* guards what follows; released around every call into the engine's users */
    pthread_cond_t cond; /* a search has an answer */
    bool on, active, news;
    char relays[NET_RELAY_LIST][NET_URL_CAP];
    size_t relay_count;
    int64_t mail_seen; /* Unix seconds of the newest mail event */

    gd_dir_t *dir;
    int udp;
    uint16_t port;
    lo_net_t *lo;
    gd_net_ws_t *ws[NET_RELAYS];
    size_t ws_count;
    struct {
        gd_net_name_t *name;
        bool stun;
    } server[NET_SERVERS];
    uint32_t local[4]; /* own addresses, network byte order */
    size_t local_count;
    char own_user[TR_NEARBY_USER_CAP];
    lo_find_t own;
    int64_t since_ms, stun_ms, net_ms, publish_ms, nodes_ms, people_ms, sources_ms, knock_item_ms;
    int state; /* 0 off, 1 starting, 2 ready, 3 offline */

    net_target_t target[NET_TARGETS];
    net_link_t link[NET_LINKS];
    net_relay_t relay;
    struct {
        char id[TR_NEARBY_ID_LEN + 1];
        int64_t ms;
    } knocked[NET_KNOCKED]; /* who answered, for the page: there, but perhaps without a way */
    net_item_t outbox[NET_QUEUE], inbox[NET_QUEUE];
    char seen[64][65]; /* mail events taken */
    size_t seen_next;
};

/* gd_net.c */
void gd_net_wake(struct gd_net *net);
/* The servers of a test build, or NULL. */
const char *gd_net_test_servers(void);
void gd_net_random(void *user, uint8_t *out, size_t n);
void gd_net_deactivate(struct gd_net *net);
void *gd_net_main(void *arg);
/* 0 off, 1 starting, 2 ready, 3 offline. */
int gd_net_state_of(struct gd_net *net, int64_t now);

/* gd_net_page.c */
/* A file in the settings folder. */
bool gd_net_file(const char *name, char out[1024]);
/* The good DHT nodes of the last run, in "dht-nodes". */
void gd_net_load_nodes(struct gd_net *net);
void gd_net_save_nodes(struct gd_net *net);
void gd_net_save(const struct gd_net *net);
size_t gd_net_relay_count(const struct gd_net *net);
const char *gd_net_relay(const struct gd_net *net, size_t i);

/* gd_net_send.c */
/* The keys that find a device: from a username and the device's id or 16-digit code. */
bool gd_net_keys(const char *user, const char *code, lo_find_t *out);
lo_signer_t gd_net_signer(struct gd_net *net);
/* Our addresses as others may try them. */
int gd_net_endpoints(struct gd_net *net, lo_addr_t out[LO_EP_MAX]);
/* A sealed record into the outbox for `to`'s relays key. */
void gd_net_post(struct gd_net *net, int kind, const uint8_t to[32], const uint8_t *data, size_t len);
void gd_net_publish(struct gd_net *net);
void gd_net_knock_item(void *user, const lo_dht_result_t *result);
void gd_net_relay_message(void *user, gd_net_ws_t *w, const char *text, size_t len);
void gd_net_send_outbox(struct gd_net *net, int64_t now);
/* Seals `plain` for each device that can be written to, and queues it. */
bool gd_net_post_devices(struct gd_net *net, const char (*devices)[TR_NEARBY_ID_LEN + 1], size_t count,
                         const uint8_t *plain, size_t len);

/* gd_net_link.c, with `mu` held */
net_link_t *gd_net_link_new(struct gd_net *net, const uint8_t n[8], const char *id, bool knocker);
void gd_net_link_meet(struct gd_net *net, net_link_t *l, const lo_record_t *r);
/* Moves bytes between a stream and its socket, and frees what is over. */
void gd_net_link_pump(struct gd_net *net, net_link_t *l, int64_t now);
void gd_net_link_want_way(void *user, lo_stream_t *s);
/* Our address changed: a direct way may work now. */
void gd_net_link_moved(struct gd_net *net);
void gd_net_link_drop(net_link_t *l);

/* gd_net_relay.c */
void gd_net_relay_init(struct gd_net *net);
void gd_net_relay_stop(struct gd_net *net);
void gd_net_relay_need(struct gd_net *net);
void gd_net_relay_other(struct gd_net *net);
bool gd_net_relay_ready(const struct gd_net *net);
bool gd_net_relay_addr(const struct gd_net *net, lo_addr_t *out);
bool gd_net_relay_wait(struct gd_net *net);
bool gd_net_relay_pending(const struct gd_net *net);
void gd_net_relay_allow_eps(struct gd_net *net, const lo_addr_t *ep, size_t count);
void gd_net_relay_net_changed(struct gd_net *net);
void gd_net_relay_udp_out(struct gd_net *net, const lo_addr_t *to);
void gd_net_relay_udp_in(struct gd_net *net, const lo_addr_t *from);
void gd_net_relay_tunnel_out(void *user, int slot, const uint8_t *data, size_t len);
void gd_net_relay_event(void *user, int slot, int event, int code);
void gd_net_relay_poll(const struct gd_net *net, struct pollfd *p);
void gd_net_relay_step(struct gd_net *net, short revents, int64_t now);
void gd_net_relay_tick(struct gd_net *net, int64_t now);
const char *gd_net_link_way(const struct gd_net *net, const net_link_t *l);
void gd_net_relay_state(const struct gd_net *net, tr_jb_t *jb);

/* gd_net_people.c, with `mu` held */
void gd_net_send_record(struct gd_net *net, const char *what, const lo_find_t *keys, const char *id,
                        const uint8_t n[8], const uint8_t *l_opt, bool item);
net_target_t *gd_net_target_by_id(struct gd_net *net, const char *id);
void gd_net_people_tick(struct gd_net *net, int64_t now);
/* A knock or here: sealed, as it came. */
void gd_net_people_heard(struct gd_net *net, const uint8_t *sealed, size_t len);
/* A kind 4455 content, sealed with our key. */
void gd_net_people_mail(struct gd_net *net, const uint8_t *sealed, size_t len);
void gd_net_people_clear(struct gd_net *net);
/* `first`, or NULL: the device's id, addresses and nodes as a code told them, tried before a lookup. */
net_target_t *gd_net_target_search(struct gd_net *net, const char *user, const char *code, const lo_record_t *first);

/* gd_net_invite.c, without `mu` */
int gd_net_code(struct gd_net *net, tr_jb_t *out, char *err, size_t cap);
int gd_net_open(struct gd_net *net, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
#endif
