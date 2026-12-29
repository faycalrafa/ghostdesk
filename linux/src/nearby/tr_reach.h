#pragma once

/* The service `reach` (contract R3, icm/docs/reach.md): other connections carried inside one that
 * is open. tr_reach.c is the service and the routes; tr_reach_stream.c the streams;
 * tr_reach_pass.c the list and the passing on. */

#include "tr_nearby_channel.h"

#include <stdbool.h>
#include <stdint.h>

/* Registers the service and starts its thread. Right after `friend`. */
bool tr_reach_add(tr_nearby_t *n);
bool tr_reach_run(tr_nearby_t *n);
/* After tr_nearby_stop() has seen the last thread go. */
void tr_reach_free(tr_nearby_t *n);
/* The list of devices changed: look again at who needs a channel. */
void tr_reach_want(tr_nearby_t *n);
/* A node passes on for others (R7). False until the node exists. */
void tr_reach_set_node(tr_nearby_t *n, bool node);
/* A device with an open channel here, or one that a node saw (R7). */
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1];
    char name[64], user[TR_NEARBY_USER_CAP], type[8];
    bool node, all; /* it is a node; everybody may see it */
} tr_reach_peer_t;
/* Those with an open channel; returns how many. */
size_t tr_reach_peers(tr_nearby_t *n, tr_reach_peer_t *out, size_t cap);
/* A node's registry (at most 64), listed to others besides them. */
void tr_reach_registry(tr_nearby_t *n, const tr_reach_peer_t *list, size_t count);
/* Devices known as nodes otherwise (at most 16): a channel is opened to them too. */
void tr_reach_nodes(tr_nearby_t *n, const char (*ids)[TR_NEARBY_ID_LEN + 1], size_t count);
/* True once after a stream was passed on; `from`: who asked. */
bool tr_reach_passed(tr_nearby_t *n, char from[TR_NEARBY_ID_LEN + 1]);
/* Active passed-on streams; returns how many. */
typedef struct {
    char from[TR_NEARBY_ID_LEN + 1], to[TR_NEARBY_ID_LEN + 1];
    uint64_t bytes;
} tr_reach_pass_t;
size_t tr_reach_passing(tr_nearby_t *n, tr_reach_pass_t *out, size_t cap);
/* One end of a socket whose bytes reach the device `to`: over its own channel when `through` is
 * empty, else passed on by `through`. -1 with errno ENOENT (gone), EDQUOT (limit) or ECONNREFUSED. */
int tr_reach_dial(tr_nearby_t *n, const char *through, const char *to, int64_t deadline);
int tr_reach_dial_given(tr_nearby_t *n, const char *to);

/* A stream that reaches the device `peer` over the Internet (R3 c): it gets the route `reach` and a
 * `reach` channel runs in it. `fd`, one end of a socket, is taken over, also on failure. */
bool tr_reach_link(tr_nearby_t *n, const tr_reach_peer_t *peer, int fd);
/* This computer is a node (tr_reach_set_node). */
bool tr_reach_is_node(tr_nearby_t *n);
/* An open channel of that device goes over the Internet (R10). Never with the engine's lock held. */
bool tr_reach_is_wan(tr_nearby_t *n, const char *device_id);

/* ---- datagrams (R3, kind 0x81), in tr_reach_pass.c ---- */

/* Called without a lock for each datagram of the device `from`. One listener; NULL: none. */
typedef void (*tr_reach_dgram_fn)(void *user, const char *from, const uint8_t *data, size_t len);
void tr_reach_dgram_listen(tr_nearby_t *n, tr_reach_dgram_fn fn, void *user);
/* A stream of its own for datagrams to `to`, over its own channel or through who reaches it.
 * Blocks until `deadline` at most. */
bool tr_reach_dgram_open(tr_nearby_t *n, const char *to, int64_t deadline);
/* Droppable. False without a stream to `to` (ours, or else one it opened), or above 1 400 bytes. */
bool tr_reach_dgram_send(tr_nearby_t *n, const char *to, const uint8_t *data, size_t len);
/* Ends every stream of datagrams with `to`. */
void tr_reach_dgram_close(tr_nearby_t *n, const char *to);

#ifdef TR_NEARBY_INTERNAL
#include "tr_nearby.h"
bool tr_reach_given_target(tr_nearby_t *n, const char *id, tr_nearby_target_t *to, char name[64], char type[8],
                           char user[64]);
#endif

#ifdef TR_REACH_INTERNAL
#include "tr_nearby.h"

#define REACH_LINKS_MAX 16
#define REACH_STREAMS_MAX 32
#define REACH_GIVEN_MAX 4
#define REACH_GIVEN_MS 30000
#define REACH_CLAIMS_MAX 64
#define REACH_WINDOW (1u << 20)
#define REACH_MORE (256u << 10)
#define REACH_CHUNK 65536u
#define REACH_DGRAM_MAX 1400u
#define REACH_STRANGER_STREAMS 2
#define REACH_STRANGER_RATE (512u << 10) /* bytes a second */
enum { REACH_DATA = 0x80, REACH_DGRAM = 0x81 };
enum { REACH_FREE, REACH_OPENING, REACH_OPEN, REACH_DEAD }; /* DEAD: a refused dial, not yet seen */

typedef struct reach_chunk {
    struct reach_chunk *next;
    size_t len, off;
    uint8_t data[];
} reach_chunk_t;

typedef struct reach_link reach_link_t;

/* `head` holds what came over the channel and waits for `fd`, or for the partner's channel. */
typedef struct {
    int state;
    uint32_t s;
    int fd;               /* -1 when passed on */
    reach_link_t *other;  /* the partner when passed on */
    int other_at;
    bool gone;            /* the far side said shut: give out what is held, then end */
    bool limited;         /* passed on for a stranger */
    bool dgram;           /* carries datagrams alone: it has no socket here */
    char peer[TR_NEARBY_ID_LEN + 1]; /* who is at the other end of one that ends here */
    reach_chunk_t *head, *tail;
    size_t held, unconfirmed, taken;
    uint64_t bytes; /* carried on a passed-on stream */
    int error; /* of a DEAD one */
} reach_stream_t;

typedef struct {
    char id[TR_NEARBY_ID_LEN + 1];
    char name[64], user[TR_NEARBY_USER_CAP], type[8];
    bool node, proved;
    int64_t tried_ms;
} reach_claim_t;

struct reach_link {
    struct tr_reach *r;
    tr_nearby_channel_t *ch;
    char device[TR_NEARBY_ID_LEN + 1];
    char name[64], user[TR_NEARBY_USER_CAP], type[8];
    bool incoming, node, all; /* what the other side says of itself */
    bool dead, dup;
    /* Over the Internet. `far`: a device that is neither our own nor a friend's gets no list and is
     * in none; `hidden`: and it came by itself, so it is not listed here either (R6). */
    bool wan, far, hidden;
    int refs, wake_fd;
    uint32_t next_s, peer_s;
    size_t queued; /* packets since the channel's queue was last empty */
    reach_stream_t st[REACH_STREAMS_MAX];
    reach_claim_t claims[REACH_CLAIMS_MAX];
    size_t claim_count;
    int64_t listed_ms, opened_ms, tokens_ms;
    uint64_t list_hash;
    size_t tokens;
};

/* A stream of tr_reach_link() until its channel is open. */
typedef struct {
    tr_reach_peer_t peer;
    int fd; /* -1 once dialled */
    int64_t until_ms; /* 0: free */
} reach_given_t;

typedef struct {
    char id[TR_NEARBY_ID_LEN + 1];
    bool pending;
    int64_t next_ms, delay_ms;
} reach_want_t;

struct tr_reach {
    tr_nearby_t *n;
    pthread_mutex_t mu; /* links, streams, wants; the engine's lock is never taken inside */
    pthread_mutex_t sync_mu; /* one writer of routes at a time; taken before `mu` */
    pthread_cond_t changed; /* a dial may go on */
    int wake_fd;
    bool node;
    reach_link_t *links[REACH_LINKS_MAX];
    tr_reach_dgram_fn dgram_fn;
    void *dgram_user;
    reach_want_t wants[TR_NEARBY_DEVICES_MAX];
    reach_given_t given[REACH_GIVEN_MAX];
    tr_reach_peer_t registry[64];
    size_t registry_count;
    char nodes[16][TR_NEARBY_ID_LEN + 1];
    size_t node_count;
    char passed_from[TR_NEARBY_ID_LEN + 1]; /* empty: nothing to tell */
};

/* tr_reach_stream.c, all with `mu` held */
reach_link_t *tr_reach_link_locked(struct tr_reach *r, const char *device);
reach_link_t *tr_reach_link_of_locked(struct tr_reach *r, const tr_nearby_channel_t *c);
void tr_reach_link_unref_locked(reach_link_t *l);
void tr_reach_link_end_locked(reach_link_t *l);
void tr_reach_wake(const reach_link_t *l);
int tr_reach_slot_locked(const reach_link_t *l);
void tr_reach_say_locked(reach_link_t *l, const char *type, uint32_t s, const char *key, const char *value);
void tr_reach_release_locked(reach_stream_t *st);
void tr_reach_dgram_mark_locked(reach_stream_t *st);
bool tr_reach_dgram_dial(tr_nearby_t *n, const char *through, const char *to, int64_t deadline);
/* tr_reach_stream.c, without the lock */
void *tr_reach_pump(void *arg);
void tr_reach_message(struct tr_reach *r, tr_nearby_channel_t *c, const tr_jv_t *m);
void tr_reach_data(struct tr_reach *r, tr_nearby_channel_t *c, uint8_t kind, const uint8_t *data, size_t len);
/* tr_reach.c, without the lock */
void tr_reach_args_text(struct tr_reach *r, char out[64]);
void tr_reach_sync_routes(struct tr_reach *r);
/* tr_reach_pass.c, without the lock */
bool tr_reach_drop_given(struct tr_reach *r, const char *id);
void tr_reach_review(struct tr_reach *r);
/* tr_reach_pass.c, with `mu` held */
void tr_reach_forget_locked(struct tr_reach *r, const char *id);
/* tr_reach_pass.c, without the lock */
void tr_reach_send_lists(struct tr_reach *r);
void tr_reach_take_list(struct tr_reach *r, tr_nearby_channel_t *c, const tr_jv_t *devices);
/* tr_reach_pass.c, with `mu` held */
void tr_reach_pass_locked(reach_link_t *from, uint32_t s, const char *to, bool from_close, bool to_close);
size_t tr_reach_tokens_locked(reach_link_t *l, size_t want);
#endif
