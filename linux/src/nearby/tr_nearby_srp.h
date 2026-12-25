#pragma once

#include "tr_nearby_identity.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TR_NEARBY_HASH_LEN 32

typedef struct {
    const void *data;
    size_t len;
} tr_nearby_part_t;

/* SHA-256 of the parts one after the other; false, with `out` zeroed, on failure. */
bool tr_nearby_hash(const tr_nearby_part_t *parts, size_t count, uint8_t out[TR_NEARBY_HASH_LEN]);

/* Pairing by passkey: SRP-6a with the 3072-bit group of RFC 5054. The asker (A) knows the
 * passkey, the asked (B) keeps only a verifier. Neither the exchange nor a listener learns
 * anything to try passkeys against. Deriving from a passkey is slow on purpose. */

#define TR_NEARBY_SRP_LEN 384 /* a number of the group, padded, big-endian */
#define TR_NEARBY_SRP_SALT_LEN 16
#define TR_NEARBY_SRP_SECRET_LEN 32
#define TR_NEARBY_PASSKEY_MIN 6 /* characters, not bytes */
#define TR_NEARBY_PASSKEY_MAX 64

typedef struct {
    uint8_t salt[TR_NEARBY_SRP_SALT_LEN];
    uint8_t v[TR_NEARBY_SRP_LEN];
} tr_nearby_verifier_t;

/* One side's part in one attempt. */
typedef struct {
    bool ready;
    uint8_t secret[TR_NEARBY_SRP_SECRET_LEN];
    uint8_t pub[TR_NEARBY_SRP_LEN];
} tr_nearby_srp_t;

/* 6 to 64 characters of valid UTF-8. Every device must hash the same bytes for the same
 * passkey, so it has to arrive composed (NFC), as keyboards type it: one holding combining
 * marks U+0300 to U+036F is refused, since "e" plus an accent would never match "é". */
bool tr_nearby_passkey_valid(const char *passkey);

/* `salt` NULL: a new random one. */
bool tr_nearby_verifier_make(const char *passkey, const uint8_t *salt, tr_nearby_verifier_t *out);
/* False for a number that no passkey gives. */
bool tr_nearby_verifier_valid(const tr_nearby_verifier_t *verifier);

/* Starts one attempt. `secret` NULL: a new random one, which is what everything but a test
 * with fixed values needs. */
bool tr_nearby_srp_begin_a(tr_nearby_srp_t *a, const uint8_t *secret);
bool tr_nearby_srp_begin_b(tr_nearby_srp_t *b, const tr_nearby_verifier_t *verifier,
                           const uint8_t *secret);
void tr_nearby_srp_wipe(tr_nearby_srp_t *side);

/* False for a public number that is 0 modulo N, which ends the attempt. */
bool tr_nearby_srp_public_valid(const uint8_t pub[TR_NEARBY_SRP_LEN]);

/* Both wipe their side, so that one attempt never serves two guesses. On failure the
 * outputs are zeroed. */

/* The proof to send, and the one B must answer with; compare that in constant time. */
bool tr_nearby_srp_finish_a(tr_nearby_srp_t *a, const char *id_a, const char *id_b,
                            const char *passkey, const uint8_t salt[TR_NEARBY_SRP_SALT_LEN],
                            const uint8_t pub_b[TR_NEARBY_SRP_LEN], uint8_t m1[TR_NEARBY_HASH_LEN],
                            uint8_t m2[TR_NEARBY_HASH_LEN]);
/* True only when `m1` proves that A knows the passkey; `m2` is then the answer. */
bool tr_nearby_srp_finish_b(tr_nearby_srp_t *b, const char *id_a, const char *id_b,
                            const tr_nearby_verifier_t *verifier,
                            const uint8_t pub_a[TR_NEARBY_SRP_LEN],
                            const uint8_t m1[TR_NEARBY_HASH_LEN], uint8_t m2[TR_NEARBY_HASH_LEN]);
