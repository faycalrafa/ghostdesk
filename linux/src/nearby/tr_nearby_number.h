#pragma once

#include "tr_nearby_identity.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Pairing by comparing a number. The asker (A) fixes its nonce with a commit before it
 * sees the nonce of the asked (B), so neither side can choose the number. */

#define TR_NEARBY_HASH_LEN 32
#define TR_NEARBY_NONCE_LEN 32
#define TR_NEARBY_NUMBER_LEN 7 /* "123 456" */

typedef struct {
    const void *data;
    size_t len;
} tr_nearby_part_t;

/* SHA-256 of the parts one after the other; false, with `out` zeroed, on failure. */
bool tr_nearby_hash(const tr_nearby_part_t *parts, size_t count, uint8_t out[TR_NEARBY_HASH_LEN]);

/* All of these return false when an id is not a valid id. */
bool tr_nearby_commit(const char *id_a, const char *id_b, const uint8_t nonce_a[TR_NEARBY_NONCE_LEN],
                      uint8_t out[TR_NEARBY_HASH_LEN]);
/* True only when `nonce_a` is the one that `commit` was made from, by A for B. */
bool tr_nearby_commit_check(const uint8_t commit[TR_NEARBY_HASH_LEN], const char *id_a,
                            const char *id_b, const uint8_t nonce_a[TR_NEARBY_NONCE_LEN]);
bool tr_nearby_number(const char *id_a, const char *id_b, const uint8_t nonce_a[TR_NEARBY_NONCE_LEN],
                      const uint8_t nonce_b[TR_NEARBY_NONCE_LEN], char out[TR_NEARBY_NUMBER_LEN + 1]);
