#pragma once

/* Shared by tr_nearby_pair.c (both sides), tr_nearby_pair_ask.c (A, which asks) and
 * tr_nearby_pair_asked.c (B, which is asked) only. Every way out but the last line of each
 * method leaves both devices as they were. */

#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#define TR_PAIRING_STEP_MS 10000

/* How a method ended. */
typedef struct {
    char reason[16]; /* empty: paired, or so far so good */
    bool tell;       /* the peer does not know yet */
} tr_pairing_end_t;

tr_pairing_end_t tr_pairing_ended(const char *reason, bool tell);
tr_pairing_end_t tr_pairing_broken_off(tr_nearby_io_t io);

/* Fills in `p`, whose descriptors tr_pairing_close() ends, also when this fails. */
bool tr_pairing_open(tr_nearby_t *n, tr_nearby_pair_t *p, const char *peer_id, const char *name, const char *type);
void tr_pairing_close(tr_nearby_pair_t *p);

/* May a request from `peer_id` run? When both owners ask each other at once, the device with
 * the smaller id stays the one that asks, so the other gives up its own request: but never
 * once a number is shown, which its owner may be about to confirm. */
bool tr_pairing_has_room_locked(const tr_nearby_t *n, const char *peer_id);
bool tr_pairing_has_room(tr_nearby_t *n, const char *peer_id);
/* The list is full, and `peer_id` is not in it. */
bool tr_pairing_list_full(tr_nearby_t *n, const char *peer_id);
/* The device as it is stored */
tr_nearby_paired_t tr_pairing_device(const tr_nearby_pair_t *p);

/* Sets the state and reports it, unless `p` was never shown or has been replaced. */
void tr_pairing_set_state(tr_nearby_t *n, tr_nearby_pair_t *p, tr_nearby_pair_state_t state, const char *reason);
/* The last thing that happens to a pairing: reports it, tells the peer, and closes. */
void tr_pairing_conclude(tr_nearby_t *n, tr_nearby_pair_t *p, tr_nearby_tls_t *t, tr_pairing_end_t end);

tr_pairing_end_t tr_pairing_say(tr_nearby_tls_t *t, const tr_nearby_step_t *step);
/* Reads one message, which must be of this kind. Its reason is empty when it is. */
tr_pairing_end_t tr_pairing_hear(tr_nearby_tls_t *t, tr_nearby_step_kind_t kind, tr_nearby_step_t *out);
bool tr_pairing_set_number(tr_nearby_t *n, tr_nearby_pair_t *p, const char *id_a, const char *id_b,
                           const uint8_t *nonce_a, const uint8_t *nonce_b);
/* The number is known: shows it and waits until both owners confirmed, in any order. The
 * device is still to be stored then. */
tr_pairing_end_t tr_pairing_compare(tr_nearby_t *n, tr_nearby_pair_t *p, tr_nearby_tls_t *t);
