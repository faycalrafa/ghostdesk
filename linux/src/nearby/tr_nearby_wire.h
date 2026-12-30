#pragma once

#include "tr_json.h"
#include "tr_nearby_account.h"
#include "tr_nearby_srp.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* JSON messages exchanged between nearby devices. Every parser here takes
 * bytes from strangers: it validates everything and never returns part of a
 * message. */

#define TR_NEARBY_FRAME_MAX 65536u
#define TR_NEARBY_FILES_MAX 256u
#define TR_NEARBY_SIZE_MAX ((UINT64_C(1) << 53) - 1)

typedef struct {
    char name[256];
    uint64_t size;
} tr_nearby_file_t;

typedef struct {
    char name[64];
    char device[8]; /* "desktop" or "phone" */
    char user[TR_NEARBY_USER_CAP]; /* this and every `user` below: empty when absent */
    char tid[17]; /* 16 hex digits for R27 resumable transfers, or empty */
    tr_nearby_file_t *files;
    size_t count;
    uint64_t total;
} tr_nearby_offer_t;

#define TR_NEARBY_HELLO_IPS_MAX 8
#define TR_NEARBY_HELLO_PEERS_MAX 16
#define TR_NEARBY_PEER_IPS_MAX 4

typedef struct {
    uint16_t port;
    char ips[TR_NEARBY_PEER_IPS_MAX][16];
    size_t ip_count;
} tr_nearby_peer_hint_t;

/* `port` is 0 unless a request told all three; then name and device are empty.
 * An answer has a name and a device, and never a port. Optional `ips` and
 * `peers` advertise reachable LAN/Tailscale endpoints for mesh discovery. */
typedef struct {
    char name[64];
    char device[8]; /* "desktop" or "phone" */
    char user[TR_NEARBY_USER_CAP]; /* only with the name */
    uint16_t port;
    char ips[TR_NEARBY_HELLO_IPS_MAX][16];
    size_t ip_count;
    tr_nearby_peer_hint_t peers[TR_NEARBY_HELLO_PEERS_MAX];
    size_t peer_count;
} tr_nearby_hello_t;

typedef enum {
    TR_NEARBY_MESSAGE_OTHER,
    TR_NEARBY_MESSAGE_OFFER,
    TR_NEARBY_MESSAGE_HELLO,
    TR_NEARBY_MESSAGE_PAIR,
    TR_NEARBY_MESSAGE_CONNECT,
    TR_NEARBY_MESSAGE_UNPAIR,
    TR_NEARBY_MESSAGE_SERVICE,
    TR_NEARBY_MESSAGE_JOIN
} tr_nearby_message_t;

typedef struct {
    char type[16];   /* "accept", "refuse", "done" or "error" */
    char reason[16]; /* a contract reason; empty when absent or unknown */
    int64_t saved;   /* only for "done" */
    int64_t file;    /* R27: -1 when absent */
    int64_t at;      /* R27: -1 when absent */
} tr_nearby_reply_t;

/* What a client's first message claims to be; its parser still has to agree. */
tr_nearby_message_t tr_nearby_message_type(const char *json, size_t len);

/* On success the caller owns `out` and calls tr_nearby_offer_free(). On failure
 * `out` is empty. File names are shown as sent, apart from control characters:
 * they may hold path separators and must be cleaned before touching the disk. */
bool tr_nearby_offer_parse(const char *json, size_t len, tr_nearby_offer_t *out);
void tr_nearby_offer_free(tr_nearby_offer_t *offer);

/* Caller frees. NULL when the offer breaks a limit, holds text that is not
 * UTF-8, or does not fit in one frame. `total` is ignored. */
char *tr_nearby_offer_build(const tr_nearby_offer_t *offer);

/* `answer`: the reply to a hello rather than the hello itself. `out` is empty on failure. */
bool tr_nearby_hello_parse(const char *json, size_t len, bool answer, tr_nearby_hello_t *out);

/* Caller frees. A request without a port is anonymous. NULL when the name is not 1 to 63
 * bytes of UTF-8. */
char *tr_nearby_hello_build(const tr_nearby_hello_t *hello, bool answer);

bool tr_nearby_reply_parse(const char *json, size_t len, tr_nearby_reply_t *out);

/* Caller frees. `reason` is used by "refuse" and "error", `saved` by "done".
 * NULL for an unknown type or reason, or a negative count. */
char *tr_nearby_reply_build(const char *type, const char *reason, int64_t saved);
/* The yes to an offer with a `tid` (R27). */
char *tr_nearby_accept_build(size_t file, uint64_t at);

/* {"v":1,"type":"join","token","name","device"}: the token of a shown QR code, 32 hex digits.
 * `token` is empty on failure. */
bool tr_nearby_join_parse(const char *json, size_t len, char token[33]);

/* ---- pairing (tr_nearby_wire_pair.c) ---- */

/* The first message, from the device that asks to pair */
typedef struct {
    char name[64];
    char device[8]; /* "desktop" or "phone" */
    char user[TR_NEARBY_USER_CAP];
    bool account; /* method "account"; false: a method of 1.9, which is refused */
    uint8_t a[TR_NEARBY_SRP_LEN]; /* only with "account" */
} tr_nearby_pair_ask_t;

typedef enum {
    TR_NEARBY_STEP_CHALLENGE,
    TR_NEARBY_STEP_PROOF,
    TR_NEARBY_STEP_PAIRED,
} tr_nearby_step_kind_t;

/* Any later message, apart from a refusal, which is a tr_nearby_reply_t */
typedef struct {
    tr_nearby_step_kind_t kind;
    uint8_t hash[TR_NEARBY_HASH_LEN];     /* the proof; not in a challenge */
    uint8_t salt[TR_NEARBY_SRP_SALT_LEN]; /* this and `b` only in a challenge */
    uint8_t b[TR_NEARBY_SRP_LEN];
} tr_nearby_step_t;

/* `out` is empty on failure. Callers free what is built. */
bool tr_nearby_pair_parse(const char *json, size_t len, tr_nearby_pair_ask_t *out);
char *tr_nearby_pair_build(const tr_nearby_pair_ask_t *ask);
bool tr_nearby_step_parse(const char *json, size_t len, tr_nearby_step_t *out);
char *tr_nearby_step_build(const tr_nearby_step_t *step);

/* ---- control and unpairing (tr_nearby_wire_access.c) ---- */

/* The first message, from the device that asks to control a computer */
typedef struct {
    char name[64];
    char device[8]; /* "desktop" or "phone" */
    char user[TR_NEARBY_USER_CAP];
} tr_nearby_connect_t;

/* What lets a device in: `port` with `token` on the local network, `url` over Tailscale.
 * Each is 0 or empty when absent. */
typedef struct {
    uint16_t port;
    char token[65];
    char url[256];
} tr_nearby_access_grant_t;

/* Who is asking, for the one that gives the permission */
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1];
    char name[64];
    char user[TR_NEARBY_USER_CAP];
    char type[8];
    uint32_t addr; /* IPv4 in network byte order */
    bool via_tailnet;
    bool paired;
} tr_nearby_access_ask_t;

#define TR_NEARBY_ACCESS_MAX 8

typedef enum {
    TR_NEARBY_ACCESS_WAITING,
    TR_NEARBY_ACCESS_GRANTED,
    TR_NEARBY_ACCESS_REFUSED,
    TR_NEARBY_ACCESS_FAILED,
} tr_nearby_access_state_t;

/* One request to control a computer, in either direction */
typedef struct {
    char id[17];
    char peer_id[TR_NEARBY_ID_LEN + 1];
    char name[64]; /* chosen by the peer unless paired: show as plain text */
    char user[TR_NEARBY_USER_CAP];
    char type[8];
    bool incoming;
    tr_nearby_access_state_t state;
    char reason[16]; /* as of a transfer; "cancelled" when withdrawn or given up */
    char url[256];   /* asking side, once granted: what to open */
} tr_nearby_access_t;

/* A request to control, as `tr_nearby_entry_t` is for a transfer */
typedef struct {
    tr_nearby_access_t pub;
    uint64_t seq; /* 0: free */
    bool finished;
    int answer;
    int stop_fd, answer_fd;
    uint32_t addr; /* of an incoming request */
} tr_nearby_request_t;

bool tr_nearby_connect_parse(const char *json, size_t len, tr_nearby_connect_t *out);
/* "https://<labels>.ts.net[:port]" and nothing after it */
bool tr_nearby_access_url_ok(const char *url);
bool tr_nearby_access_parse(const char *json, size_t len, tr_nearby_access_grant_t *out);
/* Caller frees; NULL for what the parsers would not accept. */
char *tr_nearby_connect_build(const tr_nearby_connect_t *ask);
char *tr_nearby_access_build(const tr_nearby_access_grant_t *grant);
char *tr_nearby_unpair_build(bool left);
bool tr_nearby_unpair_left(const char *json, size_t len); /* false: the receiver was removed */

/* ---- services (tr_nearby_wire_service.c, icm/docs/nearby-services.md) ---- */

/* The first message, from the device that asks to open a service */
typedef struct {
    char service[16]; /* 1 to 15 of a-z; it may name a service this version lacks */
    char name[64];
    char device[8]; /* "desktop" or "phone" */
    char form[8];   /* "tv" or empty */
    char user[TR_NEARBY_USER_CAP];
    tr_jv_t *args; /* always an object after a parse */
} tr_nearby_service_open_t;

/* On success the caller owns `out` and calls tr_nearby_service_free(); `out` is empty on failure. */
bool tr_nearby_service_parse(const char *json, size_t len, tr_nearby_service_open_t *out);
void tr_nearby_service_free(tr_nearby_service_open_t *open);
/* Caller frees. A NULL `args` is an empty object. NULL for what the parser would not accept. */
char *tr_nearby_service_build(const tr_nearby_service_open_t *open);
/* The answer that lets the asker in. Caller frees; NULL unless `args_json` is NULL or an object. */
char *tr_nearby_service_accept(const char *args_json);
/* True for an accept; the caller then frees `*args`, an object, with tr_json_free(). */
bool tr_nearby_service_accepted(const char *json, size_t len, tr_jv_t **args);

#ifdef TR_NEARBY_WIRE_INTERNAL
/* Shared by the tr_nearby_wire*.c files only. */

/* A JSON object no longer than a frame, or NULL. */
tr_jv_t *tr_nearby_wire_parse(const char *json, size_t len);
/* Copies 1 to cap-1 bytes of UTF-8, with control characters replaced. */
bool tr_nearby_wire_text(const char *src, size_t len, char *dst, size_t cap);
/* Is `v` exactly this string? */
bool tr_nearby_wire_is(const tr_jv_t *v, const char *want);
/* The "user" field of a message; empty when absent or invalid. */
void tr_nearby_wire_user(const tr_jv_t *root, char out[TR_NEARBY_USER_CAP]);
#endif
