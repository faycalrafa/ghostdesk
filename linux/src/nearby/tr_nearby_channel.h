#pragma once

#include "tr_json.h"
#include "tr_nearby_wire.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Service channels: a connection to another device that stays open, for one service, and carries
 * packets both ways (icm/docs/nearby-services.md, C1). Every function may be called from any
 * thread. */

typedef struct tr_nearby tr_nearby_t;
typedef struct tr_nearby_channel tr_nearby_channel_t;

#define TR_NEARBY_SERVICES_MAX 16
#define TR_NEARBY_CHANNELS_MAX 48
#define TR_NEARBY_CHANNELS_PER_DEVICE 8
#define TR_NEARBY_PROMPTS_MAX 3
#define TR_NEARBY_PACKET_MAX 262144u /* kind and payload */
#define TR_NEARBY_JSON_MAX 65536u
#define TR_NEARBY_QUEUE_PACKETS 512
#define TR_NEARBY_QUEUE_BYTES (4u << 20)
#define TR_NEARBY_QUEUE_DROPPABLE 12 /* 240 ms of sound; old ones are worth nothing */
#define TR_NEARBY_BT_QUEUE_BYTES (64u << 10)
#define TR_NEARBY_BT_CHUNK (4 * 1024)
#define TR_NEARBY_BT_FILES_MAX (1u << 20)
#define TR_NEARBY_BT_DEVICES_MAX 4

enum { TR_NEARBY_PACKET_PING = 0, TR_NEARBY_PACKET_JSON = 1 };

typedef enum { TR_NEARBY_STRANGER, TR_NEARBY_FRIEND, TR_NEARBY_OWN } tr_nearby_relation_t;

/* The other end of a channel, or of a request for one */
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1]; /* from its key */
    char name[64]; /* chosen by the peer unless paired: show as plain text */
    char user[TR_NEARBY_USER_CAP];
    char type[8]; /* "desktop" or "phone" */
    char form[8]; /* "tv" or empty */
    tr_nearby_relation_t relation;
    uint32_t addr; /* IPv4 in network byte order */
    bool via_tailnet;
    bool via_bluetooth;
    const tr_jv_t *args; /* of the request: an object, sent by whoever asked */
} tr_nearby_service_ask_t;

typedef enum { TR_NEARBY_LET_IN, TR_NEARBY_ASK_OWNER, TR_NEARBY_TURN_AWAY } tr_nearby_verdict_t;

/* One service, for both directions. Every channel gets exactly one on_close, after which nothing
 * else; on_open comes first unless a channel opened here was never accepted. These three run on
 * the channel's own thread, without any lock, and may call everything here and in tr_nearby.h
 * except tr_nearby_stop(). A slow on_packet slows the sender down.
 *
 * `judge` decides about a device that asks. It must only decide: after the owner said yes it is
 * asked again. To turn away it sets `reason`, a contract reason that outlives the call
 * ("unavailable" otherwise); to let in it may set `answer_args` to a JSON object, which is freed
 * by the caller.
 *
 * `quiet_ms`: a channel closes with "quiet" after that long without a packet but pings; 0: never. */
typedef struct {
    const char *name; /* 1 to 15 of a-z; kept, not copied */
    tr_nearby_verdict_t (*judge)(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args);
    void (*on_open)(void *user, tr_nearby_channel_t *channel, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args);
    void (*on_packet)(void *user, tr_nearby_channel_t *channel, uint8_t kind, const uint8_t *data, size_t len);
    void (*on_close)(void *user, tr_nearby_channel_t *channel, const char *reason);
    void *user;
    int quiet_ms;
    bool fast_only;
    /* Optional: the engine is about to stop. A thread of the service that calls the engine on its
     * own ends here; called once, on the thread that stops, without a lock. */
    void (*on_stop)(void *user);
} tr_nearby_service_t;

/* A request that waits for the owner */
typedef struct {
    char id[17];
    char service[16];
    char peer_id[TR_NEARBY_ID_LEN + 1];
    char name[64]; /* as in tr_nearby_service_ask_t: show as plain text */
    char user[TR_NEARBY_USER_CAP];
    char type[8];
    char form[8];
    tr_nearby_relation_t relation;
    bool via_tailnet;
    char args[8192]; /* JSON object, a person card at most; a request with longer ones is refused */
} tr_nearby_prompt_t;

/* Before any channel of it may exist, which is right after tr_nearby_start(). False for a bad or
 * repeated name, a missing callback or too many. */
bool tr_nearby_service_add(tr_nearby_t *n, const tr_nearby_service_t *service);

/* For tr_nearby_stop(): calls every on_stop. */
void tr_nearby_service_stopping(tr_nearby_t *n);

/* Asks a listed device for a channel. `args_json`: a JSON object, or NULL for an empty one. On
 * false nothing will be called and `err` holds a sentence. Otherwise on_close tells why when it
 * does not come to on_open. */
bool tr_nearby_channel_open(tr_nearby_t *n, const char *device_id, const char *service, const char *args_json,
                            void *tag, char out_id[17], char *err, size_t err_cap);
/* Queues one packet. `droppable`: an older such packet may give way to a newer one. False when
 * the channel is ending, or the packet breaks a limit or (droppable) finds no room. */
bool tr_nearby_channel_send(tr_nearby_channel_t *c, uint8_t kind, const void *data, size_t len, bool droppable);
/* The bytes queued and not yet being written: who sends much waits while it is large. */
size_t tr_nearby_channel_backlog(tr_nearby_channel_t *c);
/* Sends the object built in `jb`, which is used up either way. */
bool tr_nearby_channel_json(tr_nearby_channel_t *c, tr_jb_t *jb);
/* Ends the channel; `reason` is 1 to 15 of a-z, else "ended". Does nothing once it is ending. */
void tr_nearby_channel_close(tr_nearby_channel_t *c, const char *reason);
/* Ends every channel and request of this device with "unpaired". */
void tr_nearby_channel_drop_device(tr_nearby_t *n, const char *id);

/* To keep a channel beyond a callback. A kept one stays safe after it ended, and after
 * tr_nearby_stop(). */
tr_nearby_channel_t *tr_nearby_channel_ref(tr_nearby_channel_t *c);
void tr_nearby_channel_unref(tr_nearby_channel_t *c);
const char *tr_nearby_channel_id(const tr_nearby_channel_t *c);
const char *tr_nearby_channel_device(const tr_nearby_channel_t *c);
bool tr_nearby_channel_incoming(const tr_nearby_channel_t *c);
bool tr_nearby_channel_via_bluetooth(const tr_nearby_channel_t *c);
size_t tr_nearby_channel_queue_limit(const tr_nearby_channel_t *c);
void *tr_nearby_channel_tag(const tr_nearby_channel_t *c);
/* Only the service's own thread: from on_open, before on_close reads it. */
void tr_nearby_channel_set_tag(tr_nearby_channel_t *c, void *tag);
/* Optional hook to upgrade a Bluetooth-only peer to a fast route (LAN/Direct/Tailnet). */
void tr_nearby_set_fast_hook(tr_nearby_t *n, bool (*fn)(void *user, const char *device_id), void *user);

/* Copies at most `cap` requests that wait for the owner, oldest first. */
size_t tr_nearby_prompts(tr_nearby_t *n, tr_nearby_prompt_t *out, size_t cap);
/* False unless this request still waits. */
bool tr_nearby_prompt_answer(tr_nearby_t *n, const char *prompt_id, bool accept);
