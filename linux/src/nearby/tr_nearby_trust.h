#pragma once

#include "tr_nearby_account.h"
#include "tr_nearby_identity.h"
#include "tr_nearby_srp.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* What this device's owner decided: which devices are paired or removed, who may see and
 * ask, and the account. Kept in the settings folder; safe from any thread. */

typedef enum {
    TR_NEARBY_WHO_EVERYONE,
    TR_NEARBY_WHO_PAIRED,
    TR_NEARBY_WHO_NOBODY
} tr_nearby_who_t;

/* Why a device is no longer paired. */
typedef enum {
    TR_NEARBY_PARTED_HERE,   /* removed on this device, by the owner or as another own device told */
    TR_NEARBY_PARTED_LEFT,   /* it says that it has another account now */
    TR_NEARBY_PARTED_THERE,  /* it removed this device; also an older version that says no reason */
    TR_NEARBY_PARTED_ACCOUNT /* another account here, or told before: only its permissions end */
} tr_nearby_parted_t;

typedef struct tr_nearby_trust tr_nearby_trust_t;

/* "everyone", "paired", "nobody" */
const char *tr_nearby_who_name(tr_nearby_who_t who);
bool tr_nearby_who_parse(const char *name, tr_nearby_who_t *out);

/* Reads what `dir` holds. A damaged file of paired devices is set aside with ".damaged"
 * and trusts nobody; so is a damaged account, which then counts as never set up. A damaged
 * choice counts as nobody. Each is
 * reported once on stderr. NULL only without memory or with an unusable path. */
tr_nearby_trust_t *tr_nearby_trust_open(const char *dir);
void tr_nearby_trust_close(tr_nearby_trust_t *trust);

/* The changes below are kept only once they are on disk: false means nothing changed. */

/* Pairs a device, or replaces what is known about it. False too when the list is full. */
bool tr_nearby_trust_add(tr_nearby_trust_t *trust, const tr_nearby_paired_t *device);

typedef enum {
    TR_NEARBY_ADMITTED,
    TR_NEARBY_NOT_WELCOME,   /* the owner's choice does not let it ask any more */
    TR_NEARBY_OTHER_PASSKEY, /* the account changed or went meanwhile */
    TR_NEARBY_NOT_STORED
} tr_nearby_admission_t;
/* Removed devices cannot pair again until they are allowed. */
bool tr_nearby_trust_removed(tr_nearby_trust_t *trust, const char *id);
/* Returns how many, oldest first. */
size_t tr_nearby_trust_removed_list(tr_nearby_trust_t *trust, char out[TR_NEARBY_PAIRED_MAX][TR_NEARBY_ID_LEN + 1]);
/* Unpairs, if it is paired, and notes it as removed; the oldest of 64 falls out. */
bool tr_nearby_trust_block(tr_nearby_trust_t *trust, const char *id);
bool tr_nearby_trust_allow(tr_nearby_trust_t *trust, const char *id);

/* False without an account. `out` may be NULL; the caller wipes it. */
bool tr_nearby_trust_account(tr_nearby_trust_t *trust, tr_nearby_account_t *out);
/* The username alone, or empty. */
void tr_nearby_trust_user(tr_nearby_trust_t *trust, char out[TR_NEARBY_USER_CAP]);
/* Stores the account (NULL: removes it) together with an empty device list, and then
 * deletes what version 1.9 kept. */
bool tr_nearby_trust_set_account(tr_nearby_trust_t *trust, const tr_nearby_account_t *account);
bool tr_nearby_trust_setup_done(tr_nearby_trust_t *trust);
bool tr_nearby_trust_set_setup_done(tr_nearby_trust_t *trust, bool done);

/* Like tr_nearby_trust_add(), for a device that asked us, in one step with checking what the
 * owner wants right now. `verifier`: the one that the device proved to know. `wanted`: the owner
 * asked for this device too, so who may ask does not matter. */
tr_nearby_admission_t tr_nearby_trust_admit(tr_nearby_trust_t *trust, const tr_nearby_paired_t *device,
                                            const tr_nearby_verifier_t *verifier, bool wanted);
/* False too when the device is not paired. */
bool tr_nearby_trust_remove(tr_nearby_trust_t *trust, const char *id);
/* `out` may be NULL. */
bool tr_nearby_trust_find(tr_nearby_trust_t *trust, const char *id, tr_nearby_paired_t *out);
/* Returns how many, oldest pairing first. */
size_t tr_nearby_trust_list(tr_nearby_trust_t *trust, tr_nearby_paired_t out[TR_NEARBY_PAIRED_MAX]);

/* Bluetooth without a network (N8): on until the owner switches it off. */
bool tr_nearby_trust_bluetooth(tr_nearby_trust_t *trust);
bool tr_nearby_trust_set_bluetooth(tr_nearby_trust_t *trust, bool on);
tr_nearby_who_t tr_nearby_trust_who(tr_nearby_trust_t *trust);
bool tr_nearby_trust_set_who(tr_nearby_trust_t *trust, tr_nearby_who_t who);
