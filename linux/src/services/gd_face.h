#pragma once

#include "gd_services.h"
#include "nearby/tr_nearby.h"
#include "nearby/tr_nearby_friends.h"
#include "nearby/tr_person.h"

/* Profile pictures and the service "face" (contract R14, icm/docs/reach.md). Own picture and
 * those of others are in <config>/faces: <person>.jpg and <person>.json, the signed head. */

#define GD_FACE_MAX 49152u /* bytes of a picture */
#define GD_FACE_SIDE 256
#define GD_FACE_OTHERS 256

typedef struct gd_face gd_face_t;

/* Adds itself to the registry, which stops and frees it, and to the nearby engine. `people`:
 * the chat's, all NULL without a chat. */
gd_face_t *gd_face_new(gd_services_t *s, tr_nearby_trust_t *trust, gd_people_t people);
/* The `sha` of the picture of `person`, NULL for the own one; "" without a picture. */
void gd_face_sha(gd_face_t *f, const char *person, char sha[65]);
/* Calls `fn` with "image/jpeg" and the picture. False without one. */
bool gd_face_read(gd_face_t *f, const char *person, gd_chat_media_fn fn, void *user);

/* The bytes of a base64 string of a picture, to be freed; NULL when it is none or too long. */
uint8_t *gd_face_decode(const tr_jv_t *v, size_t *len);
/* FF D8 FF, one frame C0 or C2 of 256 x 256 with 1 or 3 components, no APP1 to APP15 and no
 * comment, FF D9 at the end, at most GD_FACE_MAX. */
bool gd_face_jpeg_ok(const uint8_t *d, size_t len);

/* ---- the store and the heads (gd_face_store.c), for gd_face.c ---- */

typedef struct {
    char person[33], sha[65], key[131], sig[145]; /* sha "": removed */
    int64_t at;
} gd_face_head_t;

/* A head of anybody: every field has its form, the signature is right, `key` has the id `person`
 * and `at` is at most 600 s ahead of `now`. */
bool gd_face_head_parse(const tr_jv_t *v, int64_t now, gd_face_head_t *out);
void gd_face_head_json(tr_jb_t *jb, const gd_face_head_t *h); /* writes the object */
/* A head of this person, signed with its present key; `card` is its card. */
bool gd_face_head_sign(tr_person_t *p, const tr_card_t *card, const char *sha, int64_t at, gd_face_head_t *out);
void gd_face_digest(const uint8_t *d, size_t len, char sha[65]);

typedef struct {
    gd_face_head_t head;
    bool own, friend_; /* friend_: of a friend, so it goes when the friendship ends */
} gd_face_entry_t;

/* Not safe from several threads at once. */
typedef struct gd_face_store gd_face_store_t;

gd_face_store_t *gd_face_store_open(const char *dir);
void gd_face_store_close(gd_face_store_t *s);
size_t gd_face_store_count(const gd_face_store_t *s);
const gd_face_entry_t *gd_face_store_at(const gd_face_store_t *s, size_t i);
const gd_face_entry_t *gd_face_store_find(const gd_face_store_t *s, const char *person);
/* Stores the head with its picture; `jpeg` NULL keeps the stored one, which must have the head's
 * `sha`. False with nothing changed when it cannot be written or there is no room. */
bool gd_face_store_put(gd_face_store_t *s, const gd_face_entry_t *e, const uint8_t *jpeg, size_t len);
void gd_face_store_remove(gd_face_store_t *s, const char *person);
/* The picture, to be freed; NULL without one. */
uint8_t *gd_face_store_read(const gd_face_store_t *s, const char *person, size_t *len);
/* Removes the pictures of friendships that ended, marks those of friends, and signs the own one
 * anew under a new key (`card` NULL: the own person is not known). True when a shown picture
 * changed; `own`: the own one. */
bool gd_face_store_tidy(gd_face_store_t *s, tr_person_t *person, const tr_card_t *card,
                        const tr_nearby_friend_t *friends, size_t count, bool *own);

/* A device that was asked, and when it is asked again: after a change of the own picture, under
 * another person, after a day, or a minute after a connection that broke. */
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1], person[TR_NEARBY_ID_LEN + 1];
    int64_t at_ms;
    uint64_t gen; /* of the own picture at that time */
} gd_face_peer_t;

typedef struct {
    gd_face_peer_t list[TR_NEARBY_DEVICES_MAX];
    size_t count;
} gd_face_peers_t;

/* Whether this device is to be asked now; noted as asked then. */
bool gd_face_due(gd_face_peers_t *p, const char *id, const char *person, uint64_t gen, int64_t now_ms);
void gd_face_retry(gd_face_peers_t *p, const char *id, int64_t now_ms);
