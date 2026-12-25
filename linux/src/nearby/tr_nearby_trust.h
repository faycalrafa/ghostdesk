#pragma once

#include "tr_nearby_identity.h"
#include "tr_nearby_srp.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* What this device's owner decided: which devices are paired, who may see and ask, and
 * the passkey. Kept in the settings folder; safe from any thread. */

#define TR_NEARBY_PAIRED_MAX 64

typedef enum {
    TR_NEARBY_WHO_EVERYONE,
    TR_NEARBY_WHO_PAIRED,
    TR_NEARBY_WHO_NOBODY
} tr_nearby_who_t;

/* Trust belongs to `id`; the name and type are only what the device called itself. */
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1];
    char name[64];
    char type[8];  /* "desktop" or "phone" */
    int64_t since; /* Unix time in seconds */
} tr_nearby_paired_t;

typedef struct tr_nearby_trust tr_nearby_trust_t;

/* "everyone", "paired", "nobody" */
const char *tr_nearby_who_name(tr_nearby_who_t who);
bool tr_nearby_who_parse(const char *name, tr_nearby_who_t *out);

/* Reads what `dir` holds. A damaged file of paired devices is set aside with ".damaged"
 * and trusts nobody; a damaged choice counts as nobody, a damaged passkey as none. Each is
 * reported once on stderr. NULL only without memory or with an unusable path. */
tr_nearby_trust_t *tr_nearby_trust_open(const char *dir);
void tr_nearby_trust_close(tr_nearby_trust_t *trust);

/* The changes below are kept only once they are on disk: false means nothing changed. */

/* Pairs a device, or replaces what is known about it. False too when the list is full. */
bool tr_nearby_trust_add(tr_nearby_trust_t *trust, const tr_nearby_paired_t *device);

typedef enum {
    TR_NEARBY_ADMITTED,
    TR_NEARBY_NOT_WELCOME,   /* the owner's choice does not let it ask any more */
    TR_NEARBY_OTHER_PASSKEY, /* changed or removed meanwhile */
    TR_NEARBY_NOT_STORED
} tr_nearby_admission_t;
/* Like tr_nearby_trust_add(), for a device that asked us, in one step with checking what the
 * owner wants right now. `verifier`: the one that the device proved to know, or NULL when the
 * owner compared a number. `wanted`: the owner asked for this device too, so who may ask does
 * not matter. */
tr_nearby_admission_t tr_nearby_trust_admit(tr_nearby_trust_t *trust, const tr_nearby_paired_t *device,
                                            const tr_nearby_verifier_t *verifier, bool wanted);
/* False too when the device is not paired. */
bool tr_nearby_trust_remove(tr_nearby_trust_t *trust, const char *id);
/* `out` may be NULL. */
bool tr_nearby_trust_find(tr_nearby_trust_t *trust, const char *id, tr_nearby_paired_t *out);
/* Returns how many, oldest pairing first. */
size_t tr_nearby_trust_list(tr_nearby_trust_t *trust, tr_nearby_paired_t out[TR_NEARBY_PAIRED_MAX]);

tr_nearby_who_t tr_nearby_trust_who(tr_nearby_trust_t *trust);
bool tr_nearby_trust_set_who(tr_nearby_trust_t *trust, tr_nearby_who_t who);

/* NULL removes the passkey. Takes a moment, since deriving is slow on purpose. Only the
 * verifier is kept; the caller wipes `passkey`. */
bool tr_nearby_trust_set_passkey(tr_nearby_trust_t *trust, const char *passkey);
/* False when no passkey is set. `out` may be NULL. */
bool tr_nearby_trust_verifier(tr_nearby_trust_t *trust, tr_nearby_verifier_t *out);
