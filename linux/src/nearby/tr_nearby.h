#pragma once

#include "transfer/tr_transfer.h"
#include "tr_nearby_guard.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Nearby sharing: finds devices on the local network and exchanges files with
 * them directly. Every function may be called from any thread. */

#define TR_NEARBY_DEFAULT_PORT 7445
#define TR_NEARBY_TRANSFERS_MAX 16
#define TR_NEARBY_DEVICES_MAX 64

typedef struct tr_nearby tr_nearby_t;

typedef enum {
    TR_NEARBY_WAITING, /* for an answer */
    TR_NEARBY_ACTIVE,
    TR_NEARBY_DONE,
    TR_NEARBY_REFUSED,
    TR_NEARBY_FAILED,
    TR_NEARBY_CANCELLED,
} tr_nearby_state_t;

typedef struct {
    char id[17];
    bool incoming;
    char peer_name[64]; /* chosen by the peer: proves nothing, show as plain text */
    char peer_id[33];   /* from its key, or the announced one when sending */
    char peer_type[8];  /* "desktop" or "phone" */
    bool via_tailnet;   /* over Tailscale; when sending, known once connected */
    char file[256];     /* first file */
    size_t count;
    uint64_t total;
    uint64_t done;
    tr_nearby_state_t state;
    /* A contract reason, or "unreachable", "identity" (the device is not the
     * announced one), "connection" (lost); empty when there is none. */
    char reason[16];
} tr_nearby_transfer_t;

typedef struct {
    char id[33];
    char name[64];
    char type[8];
    bool via_tailnet; /* found over Tailscale only */
} tr_nearby_device_t;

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
const char *tr_nearby_id(const tr_nearby_t *n);
const char *tr_nearby_name(const tr_nearby_t *n);
/* 0 while hidden */
uint16_t tr_nearby_port(tr_nearby_t *n);

/* Both copy at most `cap` items and return how many. Transfers: newest first. */
size_t tr_nearby_devices(tr_nearby_t *n, tr_nearby_device_t *out, size_t cap);
size_t tr_nearby_transfers(tr_nearby_t *n, tr_nearby_transfer_t *out, size_t cap);
/* Somebody looks at the list: for 30 seconds, Tailscale is searched more often. */
void tr_nearby_looking(tr_nearby_t *n);

/* Starts sending. On failure nothing was sent and `err` holds a sentence to show
 * (300 bytes always suffice). */
bool tr_nearby_send(tr_nearby_t *n, const char *device_id, const char *const *paths, size_t count,
                    char out_transfer_id[17], char *err, size_t err_cap);
/* False when the transfer is unknown, or no longer waits for an answer here. */
bool tr_nearby_answer(tr_nearby_t *n, const char *transfer_id, bool accept);
/* False when the transfer is unknown or already over. */
bool tr_nearby_cancel(tr_nearby_t *n, const char *transfer_id);

#ifdef TR_NEARBY_TEST_HOOKS
void tr_nearby_test_add_device(tr_nearby_t *n, const char *id, const char *name, const char *ip,
                               uint16_t port);
/* The device with this id says goodbye from `ip`. */
void tr_nearby_test_goodbye(tr_nearby_t *n, const char *id, const char *ip);
/* Checks every device about which another address said something. */
void tr_nearby_test_check(tr_nearby_t *n);
/* Treats every device as unseen for a minute and checks them all. */
void tr_nearby_test_expire(tr_nearby_t *n);
/* Milliseconds in which a sender must bring 1 KiB. */
void tr_nearby_test_idle(tr_nearby_t *n, int ms);
/* Where devices on Tailscale are asked, instead of the usual port. Only while no instance
 * runs. */
void tr_nearby_test_ask_port(uint16_t port);
/* Moves the clock of the Tailscale search forward. */
void tr_nearby_test_advance(tr_nearby_t *n, int64_t ms);
#endif

#ifdef TR_NEARBY_INTERNAL
/* Shared by tr_nearby.c, tr_nearby_devices.c, tr_nearby_tailnet.c, tr_nearby_receive.c
 * and tr_nearby_send.c only. */

#include "mdns/tr_mdns_browse.h"
#include "tr_nearby_tls.h"
#include "tr_nearby_wire.h"

#include <pthread.h>

/* Incoming and outgoing together never exceed TR_NEARBY_TRANSFERS_MAX, so an
 * unfinished transfer always has its place in the list. */
#define TR_NEARBY_CONNS_MAX 8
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

enum { TR_NEARBY_LAN, TR_NEARBY_TAILNET, TR_NEARBY_ROUTES };

/* One way to reach a device */
typedef struct {
    char ip[46];
    uint16_t port;    /* 0: there is no such route */
    int64_t seen_ms;  /* last known to work; Tailscale: a tr_nearby_tailnet_ms() time */
    int64_t asked_ms; /* Tailscale only: when a hello was last sent there */
    int misses;       /* Tailscale only: hellos in a row without an answer */
    bool doubted;     /* Tailscale only: the device answered elsewhere since `asked_ms` */
} tr_nearby_route_t;

/* Listed while it has a route. */
typedef struct {
    tr_mdns_found_t found; /* who it is; the address is only the last one announced */
    tr_nearby_route_t routes[TR_NEARBY_ROUTES];
    int64_t checked_ms; /* this and what follows: local network only */
    bool claimed; /* another address says that it left, or moved there */
    tr_mdns_found_t claim;
} tr_nearby_seen_t;

typedef struct {
    tr_nearby_t *owner;
    bool used;
    int fd;
    uint32_t addr;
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

/* No lock is held during network or disk work, or while calling on_change or on_devices. */
struct tr_nearby {
    /* Fixed after starting */
    tr_nearby_identity_t identity;
    SSL_CTX *ctx;
    tr_transfer_t *transfer;
    char name[64];
    int answer_timeout_ms;
    int idle_ms;
    void (*on_change)(void *, const tr_nearby_transfer_t *);
    void (*on_devices)(void *);
    bool (*tailnet)(void *, tr_nearby_tailnet_t *, const atomic_bool *);
    void *user;
    uint16_t wanted_port;
    int listen_fd; /* -1 while hidden; after starting for the listening thread only */
    int stop_fd;   /* readable once stopping */
    int wake_fd;   /* tells the discovery thread that visibility or the port changed */
    int listen_wake_fd; /* tells the listening thread that visibility changed */
    int tailnet_wake_fd; /* tells the Tailscale thread that something changed */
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
    int64_t clock_ahead_ms;  /* tests only */
    tr_nearby_ask_t asks[TR_NEARBY_ASKS_MAX];
    tr_nearby_seen_t devices[TR_NEARBY_DEVICES_MAX];
    size_t device_count;
    tr_nearby_device_t told[TR_NEARBY_DEVICES_MAX]; /* the list at the last on_devices */
    size_t told_count;
    tr_nearby_entry_t transfers[TR_NEARBY_TRANSFERS_MAX];
    uint64_t next_seq;
    tr_nearby_conn_t conns[TR_NEARBY_CONNS_MAX];
    size_t sends;
    tr_nearby_guard_t guard;
};

/* Runs `fn` on its own thread; `fn` ends with tr_nearby_worker_done(). */
bool tr_nearby_spawn(tr_nearby_t *n, void *(*fn)(void *), void *arg);
void tr_nearby_worker_done(tr_nearby_t *n);

/* Incoming: true when `peer_id` or its address already waits, or three others do. */
bool tr_nearby_request_busy(tr_nearby_t *n, const char *peer_id, uint32_t addr);
/* Fills in the id; `addr` is used when incoming. NULL when busy (incoming) or out of
 * resources. */
tr_nearby_entry_t *tr_nearby_transfer_add(tr_nearby_t *n, const tr_nearby_transfer_t *init,
                                          uint32_t addr);
void tr_nearby_transfer_announce(tr_nearby_t *n, tr_nearby_entry_t *e);
void tr_nearby_transfer_activate(tr_nearby_t *n, tr_nearby_entry_t *e);
void tr_nearby_transfer_progress(tr_nearby_t *n, tr_nearby_entry_t *e, uint64_t done);
/* Also detaches `t` from the entry's stop descriptor, which closes here. */
void tr_nearby_transfer_finish(tr_nearby_t *n, tr_nearby_entry_t *e, tr_nearby_tls_t *t,
                               tr_nearby_state_t state, const char *reason);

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

/* Listening socket on `port` (0: any); -1 when it cannot be opened. */
int tr_nearby_open_listener(uint16_t port, uint16_t *actual);
/* Opens the wanted port, or else any. */
bool tr_nearby_listen(tr_nearby_t *n);
void *tr_nearby_listen_main(void *arg);
void tr_nearby_set_name(tr_nearby_t *n, const char *name);
#endif
