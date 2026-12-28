#pragma once

#include "tr_json.h"
#include "tr_nearby_identity.h"
#include "tr_nearby_trust.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <openssl/evp.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One person on all of their devices: a P-256 key pair and the public card it signs (C12 in
 * icm/docs/nearby-services.md). The card functions are in tr_card.c, the stored person in
 * tr_person.c. Everything here is safe from any thread. */

#define TR_PERSON_WAS_MAX 4
#define TR_PERSON_DEVICES_MAX 64
#define TR_PERSON_DROPPED_MAX 64
#define TR_PERSON_GEN_MAX 0x7FFFFFFFu /* of `gen`, and of an `n` from another device */
#define TR_PERSON_SINCE_MAX ((int64_t)1 << 53)

#define TR_CARD_NO_NAME "Lightsout" /* of a card before anybody named it */

/* An earlier key: `sig` is by `key` and says that it moved `to`. All lower-case hex. */
typedef struct { char key[131], to[131], sig[145]; } tr_person_was_t;

typedef struct {
    char id[TR_NEARBY_ID_LEN + 1], key[131], name[64], sig[145];
    int64_t at;
    char devices[TR_PERSON_DEVICES_MAX][TR_NEARBY_ID_LEN + 1];
    size_t count;
    tr_person_was_t was[TR_PERSON_WAS_MAX];
    size_t was_count;
} tr_card_t;

/* A card from anybody. False, with `out` empty, unless every field has its form and the
 * signature and every `was` verify. Whether the sender is in it is for tr_card_names(). */
bool tr_card_parse(const tr_jv_t *v, tr_card_t *out);
bool tr_card_names(const tr_card_t *c, const char *device_id);
/* Whether `sig_hex` is a signature of `data` by the key `public_hex`. */
bool tr_card_verify(const char *public_hex, const char *sig_hex, const void *data, size_t len);
void tr_card_json(tr_jb_t *jb, const tr_card_t *c); /* writes the object */
/* Both parsed or issued cards: whether `next` may take the place of `stored`. */
bool tr_card_replaces(const tr_card_t *next, const tr_card_t *stored);

typedef struct tr_person tr_person_t;

/* The person of `dir`/person.json, made when there is none. NULL when the file can be neither
 * used nor safely replaced. */
tr_person_t *tr_person_open(const char *dir, const char *own_id);
void tr_person_close(tr_person_t *p); /* wipes the secret */
void tr_person_card(tr_person_t *p, tr_card_t *out);
/* True: a new card. */
bool tr_person_refresh(tr_person_t *p, const char *name, const char (*paired)[TR_NEARBY_ID_LEN + 1], size_t count);
/* A removal: a new key, a signed move and a new card. True when the device is removed now; one that
 * already was stays as it is. */
bool tr_person_drop(tr_person_t *p, const char *device_id);
bool tr_person_renew(tr_person_t *p); /* another account, or removed by another own device */
/* `device_id` is no longer paired. True: a new key. */
bool tr_person_parted(tr_person_t *p, const char *device_id, tr_nearby_parted_t why);
/* Paired again: no new key, and the device is back on the card at the next refresh. */
bool tr_person_allow(tr_person_t *p, const char *device_id);
bool tr_person_dropped(tr_person_t *p, const char *device_id);

/* A signature of the person's present key, as DER in lower-case hex. */
bool tr_person_sign(tr_person_t *p, const void *data, size_t len, char sig_hex[145]);
/* For opening what was sealed to this person: ECDH of `point` with the present key (`index` 0) or an
 * earlier one (1 is the newest), and the person id of that key. False when there is no such key. */
bool tr_person_open_ecdh(tr_person_t *p, size_t index, const uint8_t point[65], uint8_t shared[32], char id[33]);

/* For sync between own devices; the caller wipes the whole struct. */
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1];
    uint32_t n; /* odd: removed, even: allowed again */
} tr_person_drop_t;

typedef struct {
    char id[TR_NEARBY_ID_LEN + 1], secret[65];
    int64_t since;
    uint32_t gen;
    tr_person_was_t was[TR_PERSON_WAS_MAX];
    size_t was_count;
    tr_person_drop_t dropped[TR_PERSON_DROPPED_MAX];
    size_t dropped_count;
    char devices[TR_PERSON_DEVICES_MAX][TR_NEARBY_ID_LEN + 1];
    size_t count;
} tr_person_share_t;

void tr_person_share(tr_person_t *p, tr_person_share_t *out);
/* Whether our key stays against that one; true as well when both are the same. */
bool tr_person_stays(const tr_person_share_t *ours, const char *id, int64_t since, uint32_t gen);
/* The other side's key stays. False, with nothing changed, unless `theirs` really wins. */
bool tr_person_adopt(tr_person_t *p, const tr_person_share_t *theirs);
/* Ours stays, or both are the same: unites the lists; a new key when a removal was news.
 * `theirs->secret` is ignored. */
bool tr_person_unite(tr_person_t *p, const tr_person_share_t *theirs);

/* ---- shared by tr_card.c, tr_person.c and tr_person_file.c only ---- */

bool tr_card_is_hex(const char *s, size_t min, size_t max); /* lower case, an even number of digits */
void tr_card_to_hex(const uint8_t *in, size_t len, char *out);
bool tr_card_from_hex(const char *hex, uint8_t *out, size_t len); /* exactly 2 * len digits */
bool tr_card_is_id(const char *id);
/* The key pair of a secret, with its public point as hex; NULL when it is not a P-256 secret. */
EVP_PKEY *tr_card_key(const uint8_t secret[32], char public_hex[131]);
bool tr_card_id(const char *public_hex, char out[TR_NEARBY_ID_LEN + 1]); /* the person id of a key */
/* A name as a card holds it: no control characters or broken UTF-8, at most 63 bytes, never empty. */
void tr_card_clean_name(const char *in, char out[64]);
/* Both lists, each key once, ordered so that every `to` comes later; the newest four. `was` is verified. */
void tr_card_unite_was(tr_card_t *c, const tr_person_was_t *was, size_t count);
/* Everything another device sends, but for its secret, before any of it is used. */
bool tr_card_share_sound(const tr_person_share_t *t);
/* Sets `id` and `sig` from the other fields; `key` must be the public half of `pair`. */
bool tr_card_sign(EVP_PKEY *pair, tr_card_t *c);
bool tr_card_sign_move(EVP_PKEY *old, const char *old_hex, const char *to_hex, tr_person_was_t *out);
bool tr_card_move_valid(const tr_person_was_t *w); /* form and signature */
void tr_card_was_json(tr_jb_t *jb, const tr_person_was_t *was, size_t count); /* the key "was" */

#ifdef __cplusplus
}
#endif
