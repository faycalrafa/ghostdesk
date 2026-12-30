#pragma once

#include "transfer/tr_transfer.h"
#include "tr_ble.h"
#include "tr_nearby_channel.h"
#include "tr_nearby_friends.h"
#include "tr_nearby_guard.h"
#include "tr_nearby_mesh.h"
#include "tr_nearby_qr.h"
#include "tr_nearby_route.h"
#include "tr_nearby_scan.h"
#include "tr_nearby_transfer.h"
#include "tr_nearby_trust.h"
#include "tr_nearby_wire.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Nearby sharing: finds devices on the local network and exchanges files with
 * them directly. Every function may be called from any thread. */

#define TR_NEARBY_DEFAULT_PORT 7445
#define TR_NEARBY_TRANSFERS_MAX 16
#define TR_NEARBY_DEVICES_MAX 64

struct tr_person; /* tr_person.h */

typedef struct {
    char id[33];
    char name[64];
    char type[8];
    bool via_direct, via_tailnet, via_bluetooth, via_reach; /* best available route */
    char through[64]; /* via_reach: who passes on, or empty */
    bool paired;
    bool friend_;             /* accepted as a friend; never when paired */
    char user[64];            /* empty when unknown */
    char address[46];         /* on the local network, or empty */
    char tailnet_address[46]; /* on Tailscale, or empty */
    bool mismatch;            /* our username, but it failed to pair: another passkey */
    bool removed;             /* cannot pair until allowed again */
    bool tv;                  /* it announced that it is a television */
} tr_nearby_device_t;

typedef enum {
    TR_NEARBY_PAIR_CONNECTING,
    TR_NEARBY_PAIR_CONFIRMED, /* the device that asked proved the account */
    TR_NEARBY_PAIR_PAIRED,
    TR_NEARBY_PAIR_FAILED,
} tr_nearby_pair_state_t;

/* One attempt to pair with a device */
typedef struct {
    char id[17];
    char peer_id[33];
    char peer_name[64]; /* chosen by the peer: proves nothing, show as plain text */
    char peer_type[8];  /* "desktop" or "phone" */
    bool incoming;      /* false also when both owners asked each other */
    bool automatic;     /* by account: failures are never shown to people */
    char user[64];
    tr_nearby_pair_state_t state;
    /* When failed: a contract reason, "unreachable", "identity", "connection", "cancelled"
     * (here), or "version" (the other device is too old to pair). */
    char reason[16];
} tr_nearby_pairing_t;

typedef struct {
    const char *identity_path;
    const char *display_name; /* shortened to 63 bytes */
    uint16_t port;            /* 0, or a port already in use: any free one */
    tr_transfer_t *transfer;  /* must outlive the tr_nearby_t */
    int answer_timeout_ms;    /* 0: 60 seconds */
    bool discovery;
    bool hidden;              /* start neither announced nor accepting requests */
    /* Called from worker threads, in order for one transfer, for each new state
     * and a few times a second while bytes move. May call anything here except
     * tr_nearby_stop(). Optional. */
    void (*on_change)(void *user, const tr_nearby_transfer_t *transfer);
    /* Called without a lock from worker threads after what tr_nearby_devices() returns has
     * changed, perhaps before tr_nearby_start() returns. Calls may overlap, so read the
     * list again each time. May do what on_change may. Optional. */
    void (*on_devices)(void *user);
    /* Fills in the Tailscale network, or returns false when there is none. Called now
     * and then from one worker thread, and may take its time, but must return soon after
     * `stop` becomes true. Optional: without it, nothing is exchanged over Tailscale. */
    bool (*tailnet)(void *user, tr_nearby_tailnet_t *out, const atomic_bool *stop);
    /* What the owner decided about others; must outlive the tr_nearby_t. Optional: without
     * it there is no pairing, and every offer is asked about. */
    tr_nearby_trust_t *trust;
    const char *friends_dir;  /* of nearby-friends.json; NULL: that of identity_path */
    /* Called from worker threads for each new state of a pairing that people may see. May do
     * what on_change may. Optional. */
    void (*on_pairing)(void *user, const tr_nearby_pairing_t *pairing);
    /* Called once from a worker thread when wrong passkeys pause automatic pairing. May do what
     * on_change may. Optional. */
    void (*on_passkey_pause)(void *user);
    /* No longer paired: removed here or there, or another account. Optional. */
    void (*on_unpaired)(void *user, const char *id, tr_nearby_parted_t why);
    /* What lets the device in; false, or no callback: it cannot control this computer. */
    bool (*grant)(void *user, const tr_nearby_access_ask_t *ask, tr_nearby_access_grant_t *out);
    /* Each new state of a request to control, in either direction. Optional. */
    void (*on_access)(void *user, const tr_nearby_access_t *access);
    /* Called without a lock from worker threads after a request has started or stopped
     * waiting for the owner; read tr_nearby_prompts() again. May do what on_change may. Optional. */
    void (*on_prompts)(void *user);
    void *user;
    char *err; /* optional: why starting failed */
    size_t err_cap;
} tr_nearby_config_t;

tr_nearby_t *tr_nearby_start(const tr_nearby_config_t *cfg);
/* Cancels everything and returns once no thread and no callback is left. No
 * other call may be running or follow. */
void tr_nearby_stop(tr_nearby_t *n);

/* Hidden devices are not announced and have no open port; they can still send. The
 * port closes and opens a moment after the call. */
void tr_nearby_set_visible(tr_nearby_t *n, bool visible);
bool tr_nearby_visible(tr_nearby_t *n);
/* Stores the choice and follows it, which makes this device hidden or visible and ends the
 * pairing of another device that it does not allow. False, with
 * nothing changed, without a trust store or when it cannot be saved. */
bool tr_nearby_set_who(tr_nearby_t *n, tr_nearby_who_t who);
const char *tr_nearby_id(const tr_nearby_t *n);
const char *tr_nearby_name(const tr_nearby_t *n);
/* 0 while hidden */
uint16_t tr_nearby_port(tr_nearby_t *n);

/* Both copy at most `cap` items and return how many. Transfers: newest first. */
size_t tr_nearby_devices(tr_nearby_t *n, tr_nearby_device_t *out, size_t cap);
size_t tr_nearby_transfers(tr_nearby_t *n, tr_nearby_transfer_t *out, size_t cap);
/* Somebody looks at the list: for 30 seconds, Tailscale is searched more often. */
void tr_nearby_looking(tr_nearby_t *n);
/* Bluetooth LE adapter state, explicit power control, and 20s scan trigger. */
tr_ble_state_t tr_nearby_ble_state(tr_nearby_t *n);
bool tr_nearby_ble_set_powered(tr_nearby_t *n, bool on);
void tr_nearby_ble_scan_brief(tr_nearby_t *n);

/* Starts sending. On failure nothing was sent and `err` holds a sentence to show
 * (300 bytes always suffice). */
bool tr_nearby_send(tr_nearby_t *n, const char *device_id, const char *const *paths, size_t count,
                    char out_transfer_id[17], char *err, size_t err_cap);
/* False when the transfer is unknown, or no longer waits for an answer here. */
bool tr_nearby_answer(tr_nearby_t *n, const char *transfer_id, bool accept);
/* False when the transfer is unknown or already over. */
bool tr_nearby_cancel(tr_nearby_t *n, const char *transfer_id);

/* False when the pairing is unknown or already over. */
bool tr_nearby_pair_cancel(tr_nearby_t *n, const char *pairing_id);
/* The present pairing, or else the last one; false when there was none. */
bool tr_nearby_pairing(tr_nearby_t *n, tr_nearby_pairing_t *out);

/* A listed device of the same account; `err` as for tr_nearby_send(), also below. */
bool tr_nearby_pair_account(tr_nearby_t *n, const char *device_id, char out_pairing_id[17], char *err,
                            size_t err_cap);
/* NULL removes the account. Every device is unpaired, here and, when listed, there. */
bool tr_nearby_set_account(tr_nearby_t *n, const tr_nearby_account_t *account);
/* For good, until tr_nearby_trust_allow(). False unless paired or waiting, and saved. */
bool tr_nearby_unpair(tr_nearby_t *n, const char *device_id);
/* True only when exactly one listed device has this address. */
bool tr_nearby_device_at(tr_nearby_t *n, const char *ip, char out_id[33]);

/* Asks a listed device to become friends; `err` as for tr_nearby_send(). The channel `out_id`
 * of the service `friend` closes once answered: friends, or a request that waits (R4). */
bool tr_nearby_friend_ask(tr_nearby_t *n, const char *device_id, char out_id[17], char *err, size_t err_cap);
/* Ends the friendship here, with its channels, and tells every device of the person, now or when
 * it appears. `device_id` may be a person id. False unless a friend, and saved. */
bool tr_nearby_friend_end(tr_nearby_t *n, const char *device_id);
/* The person of this device (tr_person.h), which whoever opened it closes after tr_nearby_stop().
 * Set right after starting, before the services. NULL: none, and chat speaks version 1. */
void tr_nearby_set_person(tr_nearby_t *n, struct tr_person *p);
struct tr_person *tr_nearby_person_of(tr_nearby_t *n);
/* True for a device that may open `chat`, and nothing else, while only paired devices may ask.
 * Called without a lock of the engine. */
void tr_nearby_set_welcome_hook(tr_nearby_t *n, bool (*fn)(void *user, const char *device_id), void *user);
/* The friends of this instance, for as long as it runs. */
tr_nearby_friends_t *tr_nearby_friends_of(tr_nearby_t *n);
/* Asks a listed computer to let this one control it. */
bool tr_nearby_connect(tr_nearby_t *n, const char *device_id, char out_access_id[17], char *err,
                       size_t err_cap);
/* False unless this incoming request waits for an answer. */
bool tr_nearby_access_answer(tr_nearby_t *n, const char *access_id, bool accept);
bool tr_nearby_access_cancel(tr_nearby_t *n, const char *access_id);
/* Newest first. */
size_t tr_nearby_accesses(tr_nearby_t *n, tr_nearby_access_t *out, size_t cap);

#ifdef TR_NEARBY_TEST_HOOKS
void tr_nearby_test_add_device(tr_nearby_t *n, const char *id, const char *name, const char *ip,
                               uint16_t port);
/* The device with this id says goodbye from `ip`. */
void tr_nearby_test_goodbye(tr_nearby_t *n, const char *id, const char *ip);
/* Checks devices that another address said something about. */
void tr_nearby_test_check(tr_nearby_t *n);
/* Treats every device as unseen for a minute and checks them all. */
void tr_nearby_test_expire(tr_nearby_t *n);
/* Milliseconds in which a sender must bring 1 KiB, and its first message. */
void tr_nearby_test_idle(tr_nearby_t *n, int ms), tr_nearby_test_offer_wait(tr_nearby_t *n, int ms);
/* The port asked on Tailscale. Only while no instance runs. */
void tr_nearby_test_ask_port(uint16_t port);
/* Moves the clock of the Tailscale search and of the pauses in pairing forward. */
void tr_nearby_test_advance(tr_nearby_t *n, int64_t ms);
#endif

#ifdef TR_NEARBY_INTERNAL
/* Shared by tr_nearby.c, tr_nearby_devices.c, tr_nearby_tailnet.c, tr_nearby_receive.c,
 * tr_nearby_send.c, tr_nearby_pair*.c, tr_nearby_auto.c, tr_nearby_access.c, tr_nearby_channel.c
 * and tr_nearby_service.c only. */

#include "mdns/tr_mdns.h"
#include "mdns/tr_mdns_browse.h"
#include "tr_nearby_tls.h"

#include <pthread.h>

/* Incoming and outgoing together never exceed TR_NEARBY_TRANSFERS_MAX, so an
 * unfinished transfer always has its place in the list. */
#define TR_NEARBY_CONNS_MAX 8
/* With those that have lost their place and are still leaving. They never have a transfer. */
#define TR_NEARBY_CONN_SLOTS 16
#define TR_NEARBY_SENDS_MAX 8

#define TR_NEARBY_HANDSHAKE_MS 10000
#define TR_NEARBY_OFFER_MS 10000
#define TR_NEARBY_IDLE_MS 30000
#define TR_NEARBY_CHUNK (256 * 1024)

enum { TR_NEARBY_ANSWER_NONE, TR_NEARBY_ANSWER_YES, TR_NEARBY_ANSWER_NO, TR_NEARBY_ANSWER_LATE };

/* `pub`, `answer` and the descriptors are guarded by the lock. A worker may use
 * its own entry until tr_nearby_transfer_finish(), which ends it. */
typedef struct {
    tr_nearby_transfer_t pub;
    uint64_t seq; /* 0: free */
    bool finished;
    int answer;
    int stop_fd;   /* readable once cancelled */
    int answer_fd; /* readable once answered */
    uint32_t addr; /* of an incoming request */
    int64_t last_change_ms; /* worker only */
} tr_nearby_entry_t;

/* Listed while it has a route. */
typedef struct {
    tr_mdns_found_t found; /* who it is; the address is only the last one announced */
    tr_nearby_route_t routes[TR_NEARBY_ROUTES];
    int64_t checked_ms; /* this and what follows: local network only */
    bool claimed; /* another address says that it left, or moved there */
    tr_mdns_found_t claim;
} tr_nearby_seen_t;

/* Where to reach a device */
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1];
    tr_nearby_route_t routes[TR_NEARBY_ROUTES];
} tr_nearby_target_t;

/* Belongs to one worker; everything but the descriptors' use is guarded by the lock. */
typedef struct {
    tr_nearby_pairing_t pub;
    int stop_fd; /* readable once cancelled, or replaced by the peer's own request */
} tr_nearby_pair_t;

typedef struct {
    tr_nearby_t *owner;
    bool used;
    int fd;
    uint32_t addr;
    uint64_t seq; /* smaller: older */
    bool settled; /* its first message is complete, or it is paired: it keeps its place */
    bool leaving; /* it gave way to another one */
} tr_nearby_conn_t;

/* A hello being sent over Tailscale */
typedef struct {
    tr_nearby_t *owner;
    bool used;
    uint32_t addr;
    uint16_t port;
    int64_t asked_ms;
} tr_nearby_ask_t;

#define TR_NEARBY_ASKS_MAX 4

/* A request that waits for the owner; guarded by the lock */
typedef struct {
    tr_nearby_prompt_t pub;
    bool used;
    bool dropped; /* the device lost its right to ask */
    int answer;
    int answer_fd; /* readable once answered or dropped */
    uint32_t addr;
    uint64_t seq;
} tr_nearby_waiting_t;

/* What on_open gets; both trees are owned */
typedef struct {
    tr_nearby_service_ask_t ask;
    tr_jv_t *args, *answer_args;
    bool removed; /* the device was removed already when the channel was asked for */
} tr_nearby_accepted_t;

/* No lock is held during network or disk work, or while calling on_change or on_devices. */
struct tr_nearby {
    /* Fixed after starting */
    tr_nearby_identity_t identity;
    SSL_CTX *ctx;
    tr_transfer_t *transfer;
    char name[64];
    int answer_timeout_ms;
    int idle_ms, offer_ms; /* offer_ms: for the first message of a connection */
    void (*on_change)(void *, const tr_nearby_transfer_t *);
    void (*on_devices)(void *);
    bool (*tailnet)(void *, tr_nearby_tailnet_t *, const atomic_bool *);
    tr_nearby_trust_t *trust; /* has its own lock, which is not taken while holding `mu` */
    tr_nearby_friends_t *friends; /* likewise */
    void (*on_pairing)(void *, const tr_nearby_pairing_t *);
    void (*on_passkey_pause)(void *);
    void (*on_unpaired)(void *, const char *, tr_nearby_parted_t);
    bool (*grant)(void *, const tr_nearby_access_ask_t *, tr_nearby_access_grant_t *);
    void (*on_access)(void *, const tr_nearby_access_t *);
    void (*on_prompts)(void *);
    void *user;
    uint16_t wanted_port;
    int listen_fd; /* -1 while hidden; after starting for the listening thread only */
    int stop_fd;   /* readable once stopping */
    int wake_fd;   /* tells the discovery thread that visibility or the port changed */
    int listen_wake_fd; /* tells the listening thread that visibility changed */
    int tailnet_wake_fd; /* tells the Tailscale thread that something changed */
    int auto_wake_fd;    /* tells the pairing thread that the list or the account changed */
    atomic_bool quit;    /* the same as `stopping`, for the tailnet callback */

    pthread_mutex_t mu; /* guards everything below */
    pthread_cond_t idle;
    size_t workers;
    bool stopping;
    bool visible;
    uint16_t port; /* 0 while none is open */
    bool on_loopback;
    uint32_t own_tailnet_ip; /* 0 while unknown */
    bool own_tailnet_doubted; /* a connection arrived at another address of that range */
    int64_t looked_ms;       /* a tr_nearby_tailnet_ms() time; 0: never */
    int64_t clock_ahead_ms;  /* tests only; also for the pauses */
    tr_nearby_ask_t asks[TR_NEARBY_ASKS_MAX];
    tr_nearby_mesh_hint_t mesh_hints[TR_NEARBY_MESH_HINTS_MAX];
    size_t mesh_hint_count;
    tr_nearby_seen_t devices[TR_NEARBY_DEVICES_MAX];
    size_t device_count;
    tr_nearby_device_t told[TR_NEARBY_DEVICES_MAX]; /* the list at the last on_devices */
    size_t told_count;
    tr_nearby_entry_t transfers[TR_NEARBY_TRANSFERS_MAX];
    uint64_t next_seq;
    tr_nearby_conn_t conns[TR_NEARBY_CONN_SLOTS];
    uint64_t next_conn;
    size_t sends;
    tr_nearby_guard_t guard;
    tr_nearby_pair_t *pair;      /* the one that runs and may be seen; NULL: none */
    tr_nearby_pairing_t pairing; /* what was last seen; empty id: nothing yet */
    tr_nearby_pause_t passkey_pause;
    tr_nearby_request_t requests[TR_NEARBY_ACCESS_MAX];
    tr_nearby_candidate_t candidates[TR_NEARBY_DEVICES_MAX];
    size_t candidate_count, service_count;
    tr_nearby_service_t services[TR_NEARBY_SERVICES_MAX]; /* never changed once added */
    tr_nearby_let_in_t let_in; /* friends that were not asked about */
    tr_nearby_channel_t *channels[TR_NEARBY_CHANNELS_MAX];
    tr_nearby_waiting_t prompts[TR_NEARBY_PROMPTS_MAX];
    struct tr_ble_bridge *ble;
    int64_t ble_scan_until_ms;
    bool (*fast_hook)(void *, const char *); void *fast_user;
    struct tr_person *person;
    struct tr_nearby_search *search;
    struct tr_reach *reach;
    bool (*welcome_hook)(void *, const char *); void *welcome_user;
    tr_nearby_qr_t qr; /* has its own lock */
};

/* Runs `fn` on its own thread; `fn` ends with tr_nearby_worker_done(). */
bool tr_nearby_spawn(tr_nearby_t *n, void *(*fn)(void *), void *arg);
void tr_nearby_worker_done(tr_nearby_t *n);

/* A new id of a transfer or pairing */
bool tr_nearby_random_id(char out[17]);
/* The listed device with this id, or NULL; with the lock held. */
const tr_nearby_seen_t *tr_nearby_listed_locked(const tr_nearby_t *n, const char *id);

/* Is this device paired with us? */
bool tr_nearby_trusts(tr_nearby_t *n, const char *peer_id);
/* May this device ask us anything, and learn who we are? */
bool tr_nearby_welcomes(tr_nearby_t *n, const char *peer_id);
/* For the thread of one connection: forgets what it let in before. */
void tr_nearby_chat_forget(void);
/* The welcome hook admits this device for `chat`: from now on tr_nearby_welcomes() says yes to it on
 * this thread, which serves that one channel, for as long as the hook does. */
bool tr_nearby_chat_admit(tr_nearby_t *n, const char *peer_id);

/* Connects in B6 priority order (LAN -> DIRECT -> TAILNET -> REACH -> BLUETOOTH). NULL when `t` is
 * connected to the device itself; else why not, which is "" when stopped. */
const char *tr_nearby_reach_route(tr_nearby_t *n, const tr_nearby_target_t *to, tr_nearby_tls_t *t,
                                  int *route_out);
const char *tr_nearby_reach(tr_nearby_t *n, const tr_nearby_target_t *to, tr_nearby_tls_t *t,
                            bool *via_tailnet);

/* Deals with a request to pair up to closing `t`. `refusal`: a reason that applies to any
 * message, or NULL. */
void tr_nearby_pair_asked(tr_nearby_t *n, tr_nearby_tls_t *t, const char *peer_id, uint32_t addr,
                          const char *json, size_t len, const char *refusal);

/* Incoming and waiting: true when `peer_id` or its address already waits, or three others do. */
bool tr_nearby_request_busy(tr_nearby_t *n, const char *peer_id, uint32_t addr);
bool tr_nearby_busy_locked(const tr_nearby_t *n, const char *peer_id, uint32_t addr);
/* Fills in the id; `addr` is used when incoming. `init->state` is WAITING, or ACTIVE for an
 * offer that needs no answer. NULL when busy (incoming and waiting) or out of resources. */
tr_nearby_entry_t *tr_nearby_transfer_add(tr_nearby_t *n, const tr_nearby_transfer_t *init,
                                          uint32_t addr);
void tr_nearby_transfer_announce(tr_nearby_t *n, tr_nearby_entry_t *e);
void tr_nearby_transfer_activate(tr_nearby_t *n, tr_nearby_entry_t *e);
void tr_nearby_transfer_progress(tr_nearby_t *n, tr_nearby_entry_t *e, uint64_t done);
/* Also detaches `t` from the entry's stop descriptor, which closes here. */
void tr_nearby_transfer_finish(tr_nearby_t *n, tr_nearby_entry_t *e, tr_nearby_tls_t *t,
                               tr_nearby_state_t state, const char *reason);

tr_mdns_t *tr_nearby_announce(const tr_nearby_t *n, const char *service, const char *ip, uint16_t port,
                              bool anonymous, const char *user);
/* An announcement, heard by one of the browsers. */
void tr_nearby_found(tr_nearby_t *n, const tr_mdns_found_t *f);
/* Follows announcements, visibility and address changes. */
void *tr_nearby_discovery_main(void *arg);

/* `id` answered our hello at `addr`:`port` (`answered`), or introduced itself from `addr`;
 * `local` is our address on that connection. Ignored unless that is Tailscale. A working
 * route stays: another address counts only once the listed one has missed a hello, as anybody
 * can pass our hellos on to the device and so answer with its key. */
void tr_nearby_heard(tr_nearby_t *n, const char *id, const tr_nearby_hello_t *hello, uint32_t addr,
                     uint16_t port, uint32_t local, bool answered);
/* A hello sent there at `asked_ms` was not answered. */
void tr_nearby_missed(tr_nearby_t *n, uint32_t addr, uint16_t port, int64_t asked_ms);
/* Our address on Tailscale, 0 for none. A new one ends every route there. True when it is new. */
bool tr_nearby_set_own_tailnet(tr_nearby_t *n, uint32_t own);

/* Finds devices on Tailscale by asking each computer and phone there who it is. */
void *tr_nearby_tailnet_main(void *arg);
/* The clock of that search; with the lock held. */
int64_t tr_nearby_tailnet_ms(const tr_nearby_t *n);
/* Does this connection with `peer` run through Tailscale? `local` receives our address on it. */
bool tr_nearby_through_tailnet(tr_nearby_t *n, int fd, uint32_t peer, uint32_t *local);

/* May a connection to `fd` from the Tailscale address `peer` be served? */
bool tr_nearby_arrived_tailnet(tr_nearby_t *n, uint32_t peer, int fd);
/* Listening socket on `port` (0: any); -1 when it cannot be opened. */
int tr_nearby_open_listener(uint16_t port, uint16_t *actual);
/* Opens the wanted port, or else any. */
bool tr_nearby_listen(tr_nearby_t *n);
void *tr_nearby_listen_main(void *arg);
void tr_nearby_set_name(tr_nearby_t *n, const char *name);

/* Our username, or empty. */
void tr_nearby_own_user(tr_nearby_t *n, char out[64]);
/* Reports the list if it changed and wakes the automatic pairing. */
void tr_nearby_devices_changed(tr_nearby_t *n);
/* Copies who a listed device is and where; false when it is not listed. */
bool tr_nearby_target(tr_nearby_t *n, const char *device_id, tr_nearby_target_t *to, char name[64], char type[8],
                      char user[64]);
/* Pairs the devices of one account without being asked. */
void *tr_nearby_auto_main(void *arg);
void tr_nearby_auto_wake(tr_nearby_t *n);
/* An attempt with `peer_id` ended, in either direction; `reason` is empty when it paired. */
void tr_nearby_auto_done(tr_nearby_t *n, const char *peer_id, const char *reason, bool proof_sent);
/* A request to control, up to closing `t`. */
void tr_nearby_access_asked(tr_nearby_t *n, tr_nearby_tls_t *t, const char *peer_id, uint32_t addr,
                            const char *json, size_t len, const char *refusal);
/* Ends every request of this device that is not over. */
bool tr_nearby_access_drop(tr_nearby_t *n, const char *peer_id);
/* The device with this key says that it unpaired us; `left`: because it has another account. */
void tr_nearby_unpaired_by(tr_nearby_t *n, tr_nearby_tls_t *t, const char *peer_id, bool left, const char *refusal);
/* ---- services (tr_nearby_service.c, tr_nearby_channel.c) ---- */

/* A request for a channel. A channel when let in: the caller then runs it with what is in `out`
 * and frees that. Otherwise NULL, with `t` closed. */
tr_nearby_channel_t *tr_nearby_service_asked(tr_nearby_t *n, tr_nearby_tls_t *t, const char *peer_id,
                                             uint32_t addr, const char *json, size_t len, const char *refusal,
                                             tr_nearby_accepted_t *out);
void tr_nearby_accepted_free(tr_nearby_accepted_t *a);
/* A listed channel, or NULL at a limit. Ended by tr_nearby_channel_run() or _discard(). */
tr_nearby_channel_t *tr_nearby_channel_new(tr_nearby_t *n, const tr_nearby_service_t *service,
                                           const char *device, bool incoming, bool via_bt, void *tag, const char **why);
bool tr_nearby_channel_set_bt(tr_nearby_t *n, tr_nearby_channel_t *c, bool via_bt);
bool tr_nearby_try_fast(tr_nearby_t *n, const char *device_id);
void tr_nearby_channel_discard(tr_nearby_t *n, tr_nearby_channel_t *c);
/* Serves an accepted channel to its end, closing `t`. */
void tr_nearby_channel_run(tr_nearby_t *n, tr_nearby_channel_t *c, tr_nearby_tls_t *t,
                           const tr_nearby_accepted_t *accepted);
int tr_nearby_channel_wake_fd(const tr_nearby_channel_t *c);
void tr_nearby_channel_reason(tr_nearby_channel_t *c, char out[16]);
bool tr_nearby_accept_conn(tr_nearby_t *n, int fd, uint32_t addr);
void tr_nearby_ble_heard(tr_nearby_t *n, const char *id, const tr_nearby_hello_t *hello,
                         const tr_nearby_bt_addr_t *bt);
bool tr_nearby_ble_start(tr_nearby_t *n);
void tr_nearby_ble_destroy(tr_nearby_t *n);
void tr_nearby_ble_wake(tr_nearby_t *n);
#endif
