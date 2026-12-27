#include "tr_person_state.h"

#include "tr_settings.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <openssl/bn.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/x509.h>

static int by_id(const void *a, const void *b) { return strcmp(a, b); }

uint32_t tr_person_noted(const person_state_t *s, const char *id) {
    for (size_t i = 0; i < s->dropped_count; ++i) {
        if (strcmp(s->dropped[i].id, id) == 0) return s->dropped[i].n;
    }
    return 0;
}

static bool is_dropped(const person_state_t *s, const char *id) { return tr_person_noted(s, id) % 2 == 1; }

static void forget(person_state_t *s, size_t i) {
    memmove(s->dropped + i, s->dropped + i + 1, (--s->dropped_count - i) * sizeof(s->dropped[0]));
}

/* `id` is now at `n`. A full list gives up an allowed one first, then the oldest. */
void tr_person_note(person_state_t *s, const char *id, uint32_t n) {
    for (size_t i = 0; i < s->dropped_count; ++i) {
        if (strcmp(s->dropped[i].id, id) == 0) {
            forget(s, i);
            break;
        }
    }
    if (s->dropped_count == TR_PERSON_DROPPED_MAX) {
        size_t i = 0;
        while (i < s->dropped_count && s->dropped[i].n % 2 == 1) ++i;
        forget(s, i < s->dropped_count ? i : 0);
    }
    tr_person_drop_t *d = &s->dropped[s->dropped_count++];
    memset(d, 0, sizeof(*d));
    memcpy(d->id, id, TR_NEARBY_ID_LEN);
    d->n = n;
}

static void add_device(const person_state_t *s, tr_card_t *c, const char *id) {
    if (c->count < TR_PERSON_DEVICES_MAX && tr_card_is_id(id) && !is_dropped(s, id) && !tr_card_names(c, id)) {
        memcpy(c->devices[c->count++], id, TR_NEARBY_ID_LEN + 1);
    }
}

/* This device ∪ those of the card ∪ the paired ones, without the dropped ones. */
static void set_devices(person_state_t *s, const char *own, const char (*paired)[TR_NEARBY_ID_LEN + 1],
                        size_t count) {
    tr_card_t next = {.count = 1};
    memcpy(next.devices[0], own, TR_NEARBY_ID_LEN + 1);
    for (size_t i = 0; i < s->card.count; ++i) add_device(s, &next, s->card.devices[i]);
    for (size_t i = 0; paired && i < count; ++i) add_device(s, &next, paired[i]);
    qsort(next.devices, next.count, sizeof(next.devices[0]), by_id);
    memcpy(s->card.devices, next.devices, sizeof(next.devices));
    s->card.count = next.count;
}

/* Signs the card of `s` anew, later than the one before it. */
static bool issue(person_state_t *s, EVP_PKEY *pair) {
    int64_t now = (int64_t)time(NULL);
    s->card.at = now > s->card.at ? now : s->card.at + 1;
    memset(&s->card.was[s->card.was_count], 0, (TR_PERSON_WAS_MAX - s->card.was_count) * sizeof(s->card.was[0]));
    return tr_card_sign(pair, &s->card);
}

/* Keeps at most four earlier keys: a fifth pushes out the first. */
static void add_move(tr_card_t *c, const tr_person_was_t *move) {
    if (c->was_count == TR_PERSON_WAS_MAX) {
        memmove(c->was, c->was + 1, (TR_PERSON_WAS_MAX - 1) * sizeof(c->was[0]));
        --c->was_count;
    }
    c->was[c->was_count++] = *move;
}

/* `s` takes the key of `secret`; the key it had says so, unless it is forgotten. */
static bool move_to(person_state_t *s, const uint8_t secret[32], bool remember) {
    char old_hex[131], new_hex[131];
    EVP_PKEY *old = tr_card_key(s->secret, old_hex), *next = tr_card_key(secret, new_hex);
    tr_person_was_t move;
    bool ok = old && next && (!remember || tr_card_sign_move(old, old_hex, new_hex, &move));
    if (ok) {
        if (remember) {
            /* Back to an earlier key: it is the present one again, not an earlier one. */
            size_t kept = 0;
            for (size_t i = 0; i < s->card.was_count; ++i) {
                if (strcmp(s->card.was[i].key, new_hex) != 0) s->card.was[kept++] = s->card.was[i];
            }
            s->card.was_count = kept;
            add_move(&s->card, &move);
        } else {
            s->card.was_count = 0;
        }
        memcpy(s->secret, secret, 32);
        memcpy(s->card.key, new_hex, sizeof(new_hex));
        ok = issue(s, next);
    }
    EVP_PKEY_free(old);
    EVP_PKEY_free(next);
    return ok;
}

static bool new_secret(uint8_t out[32]) {
    EVP_PKEY *key = EVP_EC_gen("P-256");
    BIGNUM *d = NULL;
    bool ok = key && EVP_PKEY_get_bn_param(key, OSSL_PKEY_PARAM_PRIV_KEY, &d) == 1 && BN_bn2binpad(d, out, 32) == 32;
    BN_clear_free(d);
    EVP_PKEY_free(key);
    return ok;
}

static void wipe_secrets(person_state_t *s) {
    OPENSSL_cleanse(s->secret, sizeof(s->secret));
    OPENSSL_cleanse(s->old, sizeof(s->old));
}

/* The present key is about to give way to another one: kept for what is still sealed for it. */
static void keep_old(person_state_t *s) {
    int64_t now = (int64_t)time(NULL);
    size_t kept = 0;
    for (size_t i = 0; i < s->old_count; ++i) {
        if (s->old[i].at + TR_PERSON_OLD_S > now && strcmp(s->old[i].key, s->card.key) != 0) s->old[kept++] = s->old[i];
    }
    if (kept == TR_PERSON_OLD_MAX) memmove(s->old, s->old + 1, --kept * sizeof(s->old[0]));
    person_old_t *o = &s->old[kept];
    memcpy(o->key, s->card.key, sizeof(o->key));
    memcpy(o->secret, s->secret, sizeof(o->secret));
    o->at = now;
    s->old_count = kept + 1;
}

static void forget_old(person_state_t *s) {
    OPENSSL_cleanse(s->old, sizeof(s->old));
    s->old_count = 0;
}

/* With the lock held: `next` replaces the state once it is on disk. `next` is wiped. */
static bool commit(tr_person_t *p, person_state_t *next, bool ok) {
    ok = ok && tr_person_write_state(p->path, next);
    if (ok) p->now = *next;
    else ERR_clear_error();
    wipe_secrets(next);
    return ok;
}

static bool create(tr_person_t *p) {
    person_state_t next = {.since = (int64_t)time(NULL)};
    memcpy(next.card.name, TR_CARD_NO_NAME, sizeof(TR_CARD_NO_NAME));
    set_devices(&next, p->own, NULL, 0);
    EVP_PKEY *pair = new_secret(next.secret) ? tr_card_key(next.secret, next.card.key) : NULL;
    bool ok = commit(p, &next, pair && issue(&next, pair));
    EVP_PKEY_free(pair);
    return ok;
}

/* With the file lock: two processes may start together, and only one may create. */
static bool load_or_create(tr_person_t *p) {
    load_t res = tr_person_load(p->path, &p->now);
    if (res == LOAD_DAMAGED) {
        char aside[PATH_MAX + 16];
        snprintf(aside, sizeof(aside), "%s.damaged", p->path);
        if (rename(p->path, aside) != 0) return false;
        fprintf(stderr, "Nearby: %s was damaged and is set aside; a new person key is made\n", p->path);
        res = LOAD_MISSING;
    }
    return res == LOAD_OK || (res == LOAD_MISSING && create(p));
}

tr_person_t *tr_person_open(const char *dir, const char *own_id) {
    tr_person_t *p = dir && dir[0] && tr_card_is_id(own_id) ? calloc(1, sizeof(*p)) : NULL;
    if (!p) return NULL;
    memcpy(p->own, own_id, TR_NEARBY_ID_LEN + 1);
    int len = snprintf(p->path, sizeof(p->path), "%s/person.json", dir);
    int lock = len > 0 && (size_t)len < sizeof(p->path) ? tr_settings_lock_acquire(p->path) : -1;
    bool ok = lock >= 0 && load_or_create(p) && pthread_mutex_init(&p->mu, NULL) == 0;
    tr_settings_lock_release(lock);
    if (!ok) {
        OPENSSL_cleanse(p, sizeof(*p));
        free(p);
        return NULL;
    }
    return p;
}

void tr_person_close(tr_person_t *p) {
    if (!p) return;
    pthread_mutex_destroy(&p->mu);
    OPENSSL_cleanse(p, sizeof(*p));
    free(p);
}

void tr_person_card(tr_person_t *p, tr_card_t *out) {
    memset(out, 0, sizeof(*out));
    if (!p) return;
    pthread_mutex_lock(&p->mu);
    *out = p->now.card;
    pthread_mutex_unlock(&p->mu);
}

bool tr_person_refresh(tr_person_t *p, const char *name, const char (*paired)[TR_NEARBY_ID_LEN + 1], size_t count) {
    if (!p) return false;
    pthread_mutex_lock(&p->mu);
    person_state_t next = p->now;
    tr_card_clean_name(name, next.card.name);
    set_devices(&next, p->own, paired, count);
    bool changed = strcmp(next.card.name, p->now.card.name) != 0 || next.card.count != p->now.card.count ||
                   memcmp(next.card.devices, p->now.card.devices, next.card.count * sizeof(next.card.devices[0])) != 0;
    char public_hex[131];
    EVP_PKEY *pair = changed ? tr_card_key(next.secret, public_hex) : NULL;
    bool ok = commit(p, &next, pair && issue(&next, pair));
    pthread_mutex_unlock(&p->mu);
    EVP_PKEY_free(pair);
    return ok;
}

/* A new key that the present one vouches for, one generation later. */
static bool rotate(person_state_t *s) {
    uint8_t secret[32];
    forget_old(s); /* a device was removed: it may have had them */
    s->since = (int64_t)time(NULL);
    if (s->gen < TR_PERSON_GEN_MAX) ++s->gen;
    bool ok = new_secret(secret) && move_to(s, secret, true);
    OPENSSL_cleanse(secret, sizeof(secret));
    return ok;
}

bool tr_person_drop(tr_person_t *p, const char *device_id) {
    if (!p || !tr_card_is_id(device_id) || strcmp(device_id, p->own) == 0) return false;
    pthread_mutex_lock(&p->mu);
    bool ok = is_dropped(&p->now, device_id);
    if (!ok) {
        person_state_t next = p->now;
        tr_person_note(&next, device_id, tr_person_noted(&next, device_id) + 1); /* the next odd number */
        set_devices(&next, p->own, NULL, 0);
        ok = commit(p, &next, rotate(&next));
    }
    pthread_mutex_unlock(&p->mu);
    return ok;
}

bool tr_person_allow(tr_person_t *p, const char *device_id) {
    if (!p || !tr_card_is_id(device_id)) return false;
    pthread_mutex_lock(&p->mu);
    bool ok = !is_dropped(&p->now, device_id);
    if (!ok) {
        person_state_t next = p->now;
        tr_person_note(&next, device_id, tr_person_noted(&next, device_id) + 1); /* the next even number */
        ok = commit(p, &next, true);
    }
    pthread_mutex_unlock(&p->mu);
    return ok;
}

bool tr_person_dropped(tr_person_t *p, const char *device_id) {
    if (!p || !tr_card_is_id(device_id)) return false;
    pthread_mutex_lock(&p->mu);
    bool dropped = is_dropped(&p->now, device_id);
    pthread_mutex_unlock(&p->mu);
    return dropped;
}

bool tr_person_renew(tr_person_t *p) {
    if (!p) return false;
    uint8_t secret[32];
    pthread_mutex_lock(&p->mu);
    person_state_t next = p->now;
    next.dropped_count = 0;
    forget_old(&next); /* they were the other person's */
    next.gen = 0;
    next.card.count = 0; /* the devices were the other person's: refresh names the paired ones */
    set_devices(&next, p->own, NULL, 0);
    /* Never older than the key before it: with an equal `gen` this one gives way. */
    int64_t now = (int64_t)time(NULL);
    next.since = now > next.since ? now : next.since < TR_PERSON_SINCE_MAX ? next.since + 1 : next.since;
    bool ok = commit(p, &next, new_secret(secret) && move_to(&next, secret, false));
    pthread_mutex_unlock(&p->mu);
    OPENSSL_cleanse(secret, sizeof(secret));
    return ok;
}

bool tr_person_parted(tr_person_t *p, const char *device_id, tr_nearby_parted_t why) {
    tr_card_t card;
    tr_person_card(p, &card);
    if (why == TR_NEARBY_PARTED_ACCOUNT || !tr_card_names(&card, device_id)) return false;
    /* A removed device must not drop the one that removed it: its key would win where it comes first. */
    return why == TR_NEARBY_PARTED_THERE ? tr_person_renew(p) : tr_person_drop(p, device_id);
}

void tr_person_share(tr_person_t *p, tr_person_share_t *out) {
    memset(out, 0, sizeof(*out));
    if (!p) return;
    pthread_mutex_lock(&p->mu);
    const person_state_t *s = &p->now;
    memcpy(out->id, s->card.id, sizeof(out->id));
    tr_card_to_hex(s->secret, 32, out->secret);
    out->since = s->since;
    out->gen = s->gen;
    memcpy(out->was, s->card.was, sizeof(out->was));
    out->was_count = s->card.was_count;
    memcpy(out->dropped, s->dropped, s->dropped_count * sizeof(s->dropped[0]));
    out->dropped_count = s->dropped_count;
    memcpy(out->devices, s->card.devices, sizeof(out->devices));
    out->count = s->card.count;
    pthread_mutex_unlock(&p->mu);
}

/* A larger `gen` stays; at the same one the smaller (`since`, id). */
static bool beats(uint32_t gen, int64_t since, const char *id, uint32_t other_gen, int64_t other_since,
                  const char *other_id) {
    if (gen != other_gen) return gen > other_gen;
    if (since != other_since) return since < other_since;
    return strcmp(id, other_id) < 0;
}

bool tr_person_stays(const tr_person_share_t *ours, const char *id, int64_t since, uint32_t gen) {
    if (!ours || !id) return false;
    return strcmp(ours->id, id) == 0 || beats(ours->gen, ours->since, ours->id, gen, since, id);
}

/* The larger `n` of each id holds; this device is never removed from outside. True when a removal
 * was news here; `changed` when anything was. */
static bool take_dropped(person_state_t *s, const char *own, const tr_person_share_t *t, bool *changed) {
    bool news = false;
    for (size_t i = 0; i < t->dropped_count; ++i) {
        const tr_person_drop_t *d = &t->dropped[i];
        if (strcmp(d->id, own) == 0 || d->n <= tr_person_noted(s, d->id)) continue;
        tr_person_note(s, d->id, d->n);
        news = news || d->n % 2 == 1;
        *changed = true;
    }
    return news;
}

bool tr_person_adopt(tr_person_t *p, const tr_person_share_t *theirs) {
    uint8_t raw[32];
    char public_hex[131], id[TR_NEARBY_ID_LEN + 1];
    if (!p || !tr_card_share_sound(theirs) || !tr_card_from_hex(theirs->secret, raw, sizeof(raw))) return false;
    EVP_PKEY *pair = tr_card_key(raw, public_hex);
    bool ok = pair && tr_card_id(public_hex, id) && (!theirs->id[0] || strcmp(theirs->id, id) == 0);
    EVP_PKEY_free(pair);
    if (ok) {
        pthread_mutex_lock(&p->mu);
        person_state_t next = p->now;
        ok = strcmp(id, next.card.id) != 0 &&
             beats(theirs->gen, theirs->since, id, next.gen, next.since, next.card.id);
        if (ok) {
            bool changed = false;
            (void)take_dropped(&next, p->own, theirs, &changed); /* news is for the side that stays */
            set_devices(&next, p->own, theirs->devices, theirs->count);
            next.since = theirs->since;
            next.gen = theirs->gen;
            keep_old(&next);
            ok = move_to(&next, raw, true);
            if (ok) {
                tr_card_unite_was(&next.card, theirs->was, theirs->was_count);
                pair = tr_card_key(raw, public_hex);
                ok = pair && issue(&next, pair);
                EVP_PKEY_free(pair);
            }
        }
        ok = commit(p, &next, ok);
        pthread_mutex_unlock(&p->mu);
    }
    OPENSSL_cleanse(raw, sizeof(raw));
    return ok;
}

bool tr_person_unite(tr_person_t *p, const tr_person_share_t *theirs) {
    if (!p || !tr_card_share_sound(theirs)) return false;
    pthread_mutex_lock(&p->mu);
    person_state_t next = p->now;
    bool changed = false, news = take_dropped(&next, p->own, theirs, &changed);
    set_devices(&next, p->own, theirs->devices, theirs->count);
    tr_card_unite_was(&next.card, theirs->was, theirs->was_count);
    const tr_card_t *a = &next.card, *b = &p->now.card;
    bool card = a->count != b->count || memcmp(a->devices, b->devices, sizeof(a->devices)) != 0 ||
                a->was_count != b->was_count || memcmp(a->was, b->was, sizeof(a->was)) != 0;
    bool ok = true;
    if (news) {
        ok = commit(p, &next, rotate(&next)); /* the removed device may have this key */
    } else if (card) {
        char public_hex[131];
        EVP_PKEY *pair = tr_card_key(next.secret, public_hex);
        ok = commit(p, &next, pair && issue(&next, pair));
        EVP_PKEY_free(pair);
    } else if (changed) {
        ok = commit(p, &next, true);
    }
    wipe_secrets(&next);
    pthread_mutex_unlock(&p->mu);
    return ok;
}

bool tr_person_sign(tr_person_t *p, const void *data, size_t len, char sig_hex[145]) {
    if (!p) return false;
    char public_hex[131];
    pthread_mutex_lock(&p->mu);
    EVP_PKEY *pair = tr_card_key(p->now.secret, public_hex);
    pthread_mutex_unlock(&p->mu);
    uint8_t sig[72];
    size_t n = sizeof(sig);
    EVP_MD_CTX *md = EVP_MD_CTX_new();
    bool ok = pair && md && EVP_DigestSignInit(md, NULL, EVP_sha256(), NULL, pair) == 1 &&
              EVP_DigestSign(md, sig, &n, data, len) == 1;
    if (ok) tr_card_to_hex(sig, n, sig_hex);
    else ERR_clear_error();
    EVP_MD_CTX_free(md);
    EVP_PKEY_free(pair);
    return ok;
}

/* SubjectPublicKeyInfo of an uncompressed P-256 point, up to the point. */
static const uint8_t k_spki[] = {0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01, 0x06,
                                 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00};

bool tr_person_open_ecdh(tr_person_t *p, size_t index, const uint8_t point[65], uint8_t shared[32], char id[33]) {
    if (!p || point[0] != 0x04) return false;
    uint8_t secret[32];
    pthread_mutex_lock(&p->mu);
    const person_state_t *s = &p->now;
    const person_old_t *o = index && index <= s->old_count ? &s->old[s->old_count - index] : NULL;
    bool ok = !index || (o && o->at + TR_PERSON_OLD_S > (int64_t)time(NULL));
    if (ok) memcpy(secret, o ? o->secret : s->secret, sizeof(secret));
    pthread_mutex_unlock(&p->mu);
    if (!ok) return false;
    char public_hex[131];
    EVP_PKEY *pair = tr_card_key(secret, public_hex);
    OPENSSL_cleanse(secret, sizeof(secret));
    uint8_t der[sizeof(k_spki) + 65];
    memcpy(der, k_spki, sizeof(k_spki));
    memcpy(der + sizeof(k_spki), point, 65);
    const uint8_t *at = der;
    EVP_PKEY *peer = d2i_PUBKEY(NULL, &at, (long)sizeof(der)); /* refuses a point off the curve */
    EVP_PKEY_CTX *ctx = pair ? EVP_PKEY_CTX_new(pair, NULL) : NULL;
    size_t n = 32;
    ok = peer && ctx && EVP_PKEY_derive_init(ctx) == 1 && EVP_PKEY_derive_set_peer(ctx, peer) == 1 &&
         EVP_PKEY_derive(ctx, shared, &n) == 1 && n == 32 && tr_card_id(public_hex, id);
    if (!ok) ERR_clear_error();
    EVP_PKEY_CTX_free(ctx);
    EVP_PKEY_free(peer);
    EVP_PKEY_free(pair);
    return ok;
}
