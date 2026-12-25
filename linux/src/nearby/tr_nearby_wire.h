#pragma once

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
    tr_nearby_file_t *files;
    size_t count;
    uint64_t total;
} tr_nearby_offer_t;

/* `port` is 0 unless a request told all three; then name and device are empty.
 * An answer has a name and a device, and never a port. */
typedef struct {
    char name[64];
    char device[8]; /* "desktop" or "phone" */
    uint16_t port;
} tr_nearby_hello_t;

typedef enum {
    TR_NEARBY_MESSAGE_OTHER,
    TR_NEARBY_MESSAGE_OFFER,
    TR_NEARBY_MESSAGE_HELLO,
    TR_NEARBY_MESSAGE_PAIR
} tr_nearby_message_t;

typedef struct {
    char type[16];   /* "accept", "refuse", "done" or "error" */
    char reason[16]; /* a contract reason; empty when absent or unknown */
    int64_t saved;   /* only for "done" */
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

/* ---- pairing (tr_nearby_wire_pair.c) ---- */

/* The first message, from the device that asks to pair */
typedef struct {
    char name[64];
    char device[8]; /* "desktop" or "phone" */
    bool passkey;   /* or by comparing a number */
    uint8_t commit[TR_NEARBY_HASH_LEN]; /* only when comparing */
    uint8_t a[TR_NEARBY_SRP_LEN];       /* only by passkey */
} tr_nearby_pair_ask_t;

typedef enum {
    TR_NEARBY_STEP_NONCE,
    TR_NEARBY_STEP_REVEAL,
    TR_NEARBY_STEP_CONFIRM,
    TR_NEARBY_STEP_CHALLENGE,
    TR_NEARBY_STEP_PROOF,
    TR_NEARBY_STEP_PAIRED,
} tr_nearby_step_kind_t;

/* Any later message, apart from a refusal, which is a tr_nearby_reply_t */
typedef struct {
    tr_nearby_step_kind_t kind;
    uint8_t hash[TR_NEARBY_HASH_LEN];     /* the nonce or proof; not in confirm and challenge */
    uint8_t salt[TR_NEARBY_SRP_SALT_LEN]; /* this and `b` only in a challenge */
    uint8_t b[TR_NEARBY_SRP_LEN];
} tr_nearby_step_t;

/* `out` is empty on failure. Callers free what is built. */
bool tr_nearby_pair_parse(const char *json, size_t len, tr_nearby_pair_ask_t *out);
char *tr_nearby_pair_build(const tr_nearby_pair_ask_t *ask);
bool tr_nearby_step_parse(const char *json, size_t len, tr_nearby_step_t *out);
char *tr_nearby_step_build(const tr_nearby_step_t *step);

#ifdef TR_NEARBY_WIRE_INTERNAL
/* Shared by tr_nearby_wire.c and tr_nearby_wire_pair.c only. */
#include "tr_json.h"

/* A JSON object no longer than a frame, or NULL. */
tr_jv_t *tr_nearby_wire_parse(const char *json, size_t len);
/* Copies 1 to cap-1 bytes of UTF-8, with control characters replaced. */
bool tr_nearby_wire_text(const char *src, size_t len, char *dst, size_t cap);
/* Is `v` exactly this string? */
bool tr_nearby_wire_is(const tr_jv_t *v, const char *want);
#endif
