#include "tr_nearby_pair_internal.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/crypto.h>
#include <openssl/rand.h>

/* Pairing: A, which asks. */

/* The device with the smaller id turns our request away while its own is on the way here. */
#define CROSSING_MS 5000
#define PASSKEY_CAP (TR_NEARBY_PASSKEY_MAX * 4 + 1)

typedef struct {
    tr_nearby_t *owner;
    tr_nearby_target_t target;
    tr_nearby_pair_t pair;
    char passkey[PASSKEY_CAP]; /* empty: compare a number */
} job_t;

static tr_pairing_end_t store(job_t *j) {
    tr_nearby_paired_t d = tr_pairing_device(&j->pair);
    return tr_nearby_trust_add(j->owner->trust, &d) ? (tr_pairing_end_t){0} : tr_pairing_ended("storage", true);
}

static tr_pairing_end_t ask_first(job_t *j, tr_nearby_tls_t *t, tr_nearby_pair_ask_t *ask, tr_nearby_step_kind_t kind,
                                  tr_nearby_step_t *answer) {
    memcpy(ask->name, j->owner->name, sizeof(ask->name));
    snprintf(ask->device, sizeof(ask->device), "desktop");
    tr_nearby_io_t io = tr_nearby_frame_write(t, tr_nearby_pair_build(ask), TR_PAIRING_STEP_MS);
    if (io != TR_NEARBY_IO_OK) return tr_pairing_broken_off(io);
    tr_pairing_end_t end = tr_pairing_hear(t, kind, answer);
    /* What a version without pairing says to a message that it does not know */
    if (!end.tell && strcmp(end.reason, "invalid") == 0) end = tr_pairing_ended("version", false);
    return end;
}

static tr_pairing_end_t ask_compare(job_t *j, tr_nearby_tls_t *t) {
    tr_nearby_t *n = j->owner;
    tr_nearby_pair_ask_t ask = {0};
    tr_nearby_step_t mine = {.kind = TR_NEARBY_STEP_REVEAL}, theirs;
    if (RAND_bytes(mine.hash, sizeof(mine.hash)) != 1 ||
        !tr_nearby_commit(n->identity.id, j->target.id, mine.hash, ask.commit)) {
        return tr_pairing_ended("storage", false);
    }
    tr_pairing_end_t end = ask_first(j, t, &ask, TR_NEARBY_STEP_NONCE, &theirs);
    if (!end.reason[0]) end = tr_pairing_say(t, &mine);
    if (end.reason[0]) return end;
    if (!tr_pairing_set_number(n, &j->pair, n->identity.id, j->target.id, mine.hash, theirs.hash)) {
        return tr_pairing_ended("invalid", true);
    }
    end = tr_pairing_compare(n, &j->pair, t);
    return end.reason[0] ? end : store(j);
}

static tr_pairing_end_t ask_passkey(job_t *j, tr_nearby_tls_t *t) {
    tr_nearby_pair_ask_t ask = {.passkey = true};
    tr_nearby_srp_t side;
    if (!tr_nearby_srp_begin_a(&side, NULL)) return tr_pairing_ended("storage", false);
    memcpy(ask.a, side.pub, sizeof(ask.a));
    tr_nearby_step_t answer, proof = {.kind = TR_NEARBY_STEP_PROOF};
    uint8_t expected[TR_NEARBY_HASH_LEN];
    tr_pairing_end_t end = ask_first(j, t, &ask, TR_NEARBY_STEP_CHALLENGE, &answer);
    if (!end.reason[0] && !tr_nearby_srp_finish_a(&side, j->owner->identity.id, j->target.id, j->passkey,
                                                  answer.salt, answer.b, proof.hash, expected)) {
        end = tr_pairing_ended("invalid", true);
    }
    tr_nearby_srp_wipe(&side);
    OPENSSL_cleanse(j->passkey, sizeof(j->passkey));
    if (!end.reason[0]) end = tr_pairing_say(t, &proof);
    if (!end.reason[0]) end = tr_pairing_hear(t, TR_NEARBY_STEP_PAIRED, &answer);
    /* Without the right answer, that device does not know the passkey itself. */
    if (!end.reason[0] && CRYPTO_memcmp(answer.hash, expected, sizeof(expected)) != 0) {
        end = tr_pairing_ended("passkey", false);
    }
    OPENSSL_cleanse(expected, sizeof(expected));
    return end.reason[0] ? end : store(j);
}

/* Both owners asked at once and the other request goes first: it takes our place when it
 * arrives, which rings our stop descriptor. False when it does not come. */
static bool wait_for_theirs(const job_t *j) {
    struct pollfd p[2] = {{.fd = j->owner->stop_fd, .events = POLLIN}, {.fd = j->pair.stop_fd, .events = POLLIN}};
    return poll(p, 2, CROSSING_MS) > 0;
}

static void *pair_main(void *arg) {
    job_t *j = arg;
    tr_nearby_t *n = j->owner;
    tr_nearby_tls_t t = {.fd = -1, .stop_fd = {n->stop_fd, j->pair.stop_fd}};
    tr_pairing_set_state(n, &j->pair, TR_NEARBY_PAIR_CONNECTING, "");
    bool via_tailnet;
    const char *why = tr_nearby_reach(n, &j->target, &t, &via_tailnet);
    tr_pairing_end_t end = why             ? tr_pairing_ended(why[0] ? why : "cancelled", false)
                   : j->passkey[0] ? ask_passkey(j, &t)
                                   : ask_compare(j, &t);
    if (strcmp(end.reason, "busy") == 0 && tr_pairing_has_room(n, j->target.id) && wait_for_theirs(j)) {
        end = tr_pairing_ended("cancelled", false);
    }
    tr_pairing_conclude(n, &j->pair, &t, end);
    OPENSSL_cleanse(j, sizeof(*j));
    free(j);
    tr_nearby_worker_done(n);
    return NULL;
}

/* ---- starting ---- */

const char *tr_nearby_passkey_problem(const char *passkey) {
    const unsigned char *s = (const unsigned char *)(passkey ? passkey : "");
    for (size_t i = 0; s[i]; ++i) {
        if (s[i] < 0x20 || s[i] == 0x7F || (s[i] == 0xC2 && s[i + 1] >= 0x80 && s[i + 1] < 0xA0)) {
            return "A passkey cannot contain control characters.";
        }
        if ((s[i] == 0xCC && s[i + 1] >= 0x80) || (s[i] == 0xCD && s[i + 1] >= 0x80 && s[i + 1] < 0xB0)) {
            return "This passkey contains an accent that not every device can type. Choose another character.";
        }
    }
    return tr_nearby_passkey_valid(passkey) ? NULL : "A passkey needs 6 to 64 characters.";
}

/* NULL when the pairing may start, and then it is the one that runs. */
static const char *claim(tr_nearby_t *n, const char *device_id, job_t *j) {
    tr_nearby_target_t *to = &j->target;
    char name[64] = "", type[8] = "";
    pthread_mutex_lock(&n->mu);
    const tr_nearby_seen_t *d = tr_nearby_listed_locked(n, device_id);
    if (d) {
        memcpy(to->id, d->found.id, sizeof(to->id));
        memcpy(to->routes, d->routes, sizeof(to->routes));
        snprintf(name, sizeof(name), "%s", d->found.name);
        snprintf(type, sizeof(type), "%s", strcmp(d->found.type, "phone") == 0 ? "phone" : "desktop");
    }
    pthread_mutex_unlock(&n->mu);
    if (!d) return "That device is no longer nearby.";
    if (tr_pairing_list_full(n, to->id)) return "Remove a paired device first.";
    if (!tr_pairing_open(n, &j->pair, to->id, name, type)) return "Pairing could not be started.";
    pthread_mutex_lock(&n->mu);
    bool free_now = !n->pair;
    if (free_now) {
        n->pair = &j->pair;
        n->pairing = j->pair.pub;
    }
    pthread_mutex_unlock(&n->mu);
    return free_now ? NULL : "Another pairing is running. Try again when it ends.";
}

bool tr_nearby_pair(tr_nearby_t *n, const char *device_id, const char *passkey, char out_pairing_id[17],
                    char *err, size_t err_cap) {
    if (err_cap) err[0] = '\0';
    out_pairing_id[0] = '\0';
    const char *why = !n->trust ? "This device cannot pair." : passkey ? tr_nearby_passkey_problem(passkey) : NULL;
    job_t *j = why ? NULL : calloc(1, sizeof(*j));
    if (!why && !j) why = "Not enough memory.";
    if (!why) {
        j->owner = n;
        j->pair.stop_fd = j->pair.answer_fd = -1;
        if (passkey) snprintf(j->passkey, sizeof(j->passkey), "%s", passkey);
        why = claim(n, device_id, j);
    }
    if (!why) {
        /* Copied now: once the worker runs, the job is its own. */
        memcpy(out_pairing_id, j->pair.pub.id, 17);
        if (tr_nearby_spawn(n, pair_main, j)) return true;
        out_pairing_id[0] = '\0';
        why = "Pairing could not be started.";
        tr_pairing_set_state(n, &j->pair, TR_NEARBY_PAIR_FAILED, "");
    }
    if (j) {
        tr_pairing_close(&j->pair);
        OPENSSL_cleanse(j, sizeof(*j));
        free(j);
    }
    snprintf(err, err_cap, "%s", why);
    return false;
}
