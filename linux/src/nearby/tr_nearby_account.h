#pragma once

#include "tr_json.h"
#include "tr_nearby_identity.h"
#include "tr_nearby_srp.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The username and passkey that the owner uses on every one of their devices, and what the
 * automatic pairing of those devices remembers. */

#define TR_NEARBY_USER_CAP 64
#define TR_NEARBY_SECRET_CAP 65

/* `secret` takes the place of the passkey between two devices of one account. The passkey
 * itself is never kept. */
typedef struct {
    char user[TR_NEARBY_USER_CAP];
    char secret[TR_NEARBY_SECRET_CAP];
    tr_nearby_verifier_t verifier; /* made from `secret` */
} tr_nearby_account_t;

/* 2 to 32 code points and at most 63 bytes once spaces at both ends are gone, without control
 * characters or combining marks. `out` receives that form, or is empty. */
bool tr_nearby_user_clean(const char *in, char out[TR_NEARBY_USER_CAP]);
/* Both cleaned. The case of ASCII letters does not matter; an empty one equals nothing. */
bool tr_nearby_user_equal(const char *a, const char *b);
/* Why some passkey cannot be typed on every device; NULL when it can. */
const char *tr_nearby_passkey_chars(const char *passkey);
/* Why these cannot be a new account, as a sentence to show; NULL when they can. */
const char *tr_nearby_account_problem(const char *user, const char *passkey);
/* Takes a moment, since deriving is slow on purpose. The caller wipes `passkey` and `out`. */
bool tr_nearby_account_make(const char *user, const char *passkey, tr_nearby_account_t *out);

/* The account file. The caller wipes and frees what is built. */
char *tr_nearby_account_json(const tr_nearby_account_t *account, size_t *len);
bool tr_nearby_account_parse(const tr_jv_t *root, tr_nearby_account_t *out);

typedef enum { TR_NEARBY_FILE_OK, TR_NEARBY_FILE_MISSING, TR_NEARBY_FILE_DAMAGED, TR_NEARBY_FILE_FAILED } tr_nearby_file_result_t;
/* Damaged: not JSON, or not a plain file of this user. The caller frees `root`. */
tr_nearby_file_result_t tr_nearby_file_read(const char *path, tr_jv_t **root);
/* Exactly `len` bytes in lowercase. */
bool tr_nearby_hex_read(const tr_jv_t *v, uint8_t *out, size_t len);
void tr_nearby_hex_kv(tr_jb_t *jb, const char *key, const uint8_t *bytes, size_t len);

/* ---- the list of devices ---- */

#define TR_NEARBY_PAIRED_MAX 64

/* Trust belongs to `id`; the name and type are only what the device called itself. */
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1];
    char name[64];
    char user[TR_NEARBY_USER_CAP]; /* empty when it has none */
    char type[8];  /* "desktop" or "phone" */
    int64_t since; /* Unix time in seconds */
} tr_nearby_paired_t;

/* The content of nearby-devices.json */
typedef struct {
    tr_nearby_paired_t devices[TR_NEARBY_PAIRED_MAX];
    size_t count;
    char removed[TR_NEARBY_PAIRED_MAX][TR_NEARBY_ID_LEN + 1]; /* oldest first */
    size_t removed_count;
} tr_nearby_list_t;

bool tr_nearby_paired_valid(const tr_nearby_paired_t *d);
/* False, with `out` partly filled, when one entry is wrong: nothing in it can be believed then. */
bool tr_nearby_list_parse(const tr_jv_t *root, tr_nearby_list_t *out);
char *tr_nearby_list_json(const tr_nearby_list_t *list, size_t *len);

/* ---- automatic pairing (tr_nearby_auto.c) ---- */

typedef struct {
    char id[TR_NEARBY_ID_LEN + 1];
    int64_t seen_ms;       /* since when it is a candidate; 0: it is none at present */
    int64_t not_before_ms;
    int64_t wait_ms;       /* the last pause that was doubled */
    bool stopped;          /* not again until the account changes */
    bool mismatch;         /* our username, but another passkey */
} tr_nearby_candidate_t;

/* Which one to ask now, or -1. The device with the smaller id asks at once, the other once
 * it has seen the candidate for 15 s. */
int tr_nearby_auto_next(const tr_nearby_candidate_t *candidates, size_t count, const char *own_id,
                        int64_t now_ms);
/* Notes how an attempt of ours ended; `reason` is empty when it paired. */
void tr_nearby_auto_result(tr_nearby_candidate_t *c, const char *reason, bool proof_sent, int64_t now_ms);
