#include "tr_nearby_pair_internal.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/crypto.h>

/* Pairing: A, which asks. */

/* The device with the smaller id turns our request away while its own is on the way here. */
#define CROSSING_MS 5000

typedef struct {
    tr_nearby_t *owner;
    tr_nearby_target_t target;
    tr_nearby_pair_t pair;
    char secret[TR_NEARBY_SECRET_CAP]; /* of the account */
    tr_nearby_verifier_t verifier;     /* of the same account: says whether it still is that one */
    bool proof_sent, proved;           /* our proof left; the right answer came */
} job_t;

static tr_pairing_end_t store(job_t *j) {
    tr_nearby_paired_t d = tr_pairing_device(&j->pair);
    switch (tr_nearby_trust_admit(j->owner->trust, &d, &j->verifier, true)) {
    case TR_NEARBY_ADMITTED:
        return (tr_pairing_end_t){0};
    case TR_NEARBY_NOT_WELCOME:
        return tr_pairing_ended("hidden", true);
    case TR_NEARBY_OTHER_PASSKEY: /* our account changed meanwhile: that says nothing about the other device */
        j->proof_sent = false;
        return tr_pairing_ended("cancelled", true);
    default:
        return tr_pairing_ended("storage", true);
    }
}

static tr_pairing_end_t ask_first(job_t *j, tr_nearby_tls_t *t, tr_nearby_pair_ask_t *ask, tr_nearby_step_kind_t kind,
                                  tr_nearby_step_t *answer) {
    memcpy(ask->name, j->owner->name, sizeof(ask->name));
    snprintf(ask->device, sizeof(ask->device), "desktop");
    tr_nearby_own_user(j->owner, ask->user);
    tr_nearby_io_t io = tr_nearby_frame_write(t, tr_nearby_pair_build(ask), TR_PAIRING_STEP_MS);
    if (io != TR_NEARBY_IO_OK) return tr_pairing_broken_off(io);
    tr_pairing_end_t end = tr_pairing_hear(t, kind, answer);
    /* What a version without pairing says to a message that it does not know */
    if (!end.tell && strcmp(end.reason, "invalid") == 0) end = tr_pairing_ended("version", false);
    return end;
}

static tr_pairing_end_t ask_account(job_t *j, tr_nearby_tls_t *t) {
    tr_nearby_pair_ask_t ask = {.account = true};
    tr_nearby_srp_t side;
    if (!tr_nearby_srp_begin_a(&side, NULL)) return tr_pairing_ended("storage", false);
    memcpy(ask.a, side.pub, sizeof(ask.a));
    tr_nearby_step_t answer, proof = {.kind = TR_NEARBY_STEP_PROOF};
    uint8_t expected[TR_NEARBY_HASH_LEN];
    tr_pairing_end_t end = ask_first(j, t, &ask, TR_NEARBY_STEP_CHALLENGE, &answer);
    if (!end.reason[0] && !tr_nearby_srp_finish_a(&side, j->owner->identity.id, j->target.id, j->secret,
                                                  answer.salt, answer.b, proof.hash, expected)) {
        end = tr_pairing_ended("invalid", true);
    }
    tr_nearby_srp_wipe(&side);
    OPENSSL_cleanse(j->secret, sizeof(j->secret));
    if (!end.reason[0]) {
        j->proof_sent = true; /* it counts even when the write fails half-way */
        end = tr_pairing_say(t, &proof);
    }
    if (!end.reason[0]) end = tr_pairing_hear(t, TR_NEARBY_STEP_PAIRED, &answer);
    /* Without the right answer, that device does not know the passkey itself. */
    if (!end.reason[0] && CRYPTO_memcmp(answer.hash, expected, sizeof(expected)) != 0) {
        end = tr_pairing_ended("passkey", false);
    }
    j->proved = !end.reason[0];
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
    tr_pairing_end_t end = why ? tr_pairing_ended(why[0] ? why : "cancelled", false) : ask_account(j, &t);
    if (strcmp(end.reason, "busy") == 0 && tr_pairing_has_room(n, j->target.id) && wait_for_theirs(j)) {
        end = tr_pairing_ended("cancelled", false);
    }
    pthread_mutex_lock(&n->mu);
    bool paused = tr_nearby_pause_end(&n->passkey_pause, j->proof_sent && !j->proved, tr_nearby_tailnet_ms(n),
                                      TR_NEARBY_PAUSE_LONGEST_MS);
    pthread_mutex_unlock(&n->mu);
    tr_nearby_auto_done(n, j->target.id, end.reason, j->proof_sent);
    tr_pairing_conclude(n, &j->pair, &t, end);
    tr_nearby_devices_changed(n);
    tr_nearby_auto_wake(n);
    if (paused && n->on_passkey_pause) n->on_passkey_pause(n->user);
    OPENSSL_cleanse(j, sizeof(*j));
    free(j);
    tr_nearby_worker_done(n);
    return NULL;
}

/* ---- starting ---- */

/* NULL when the pairing may start, and then it is the one that runs. */
static const char *claim(tr_nearby_t *n, const char *device_id, job_t *j) {
    tr_nearby_target_t *to = &j->target;
    char name[64] = "", type[8] = "", user[64] = "";
    if (!tr_nearby_target(n, device_id, to, name, type, user)) return "That device is no longer nearby.";
    if (tr_pairing_list_full(n, to->id)) return "Remove a paired device first.";
    char own[64]; /* proving the secret proves the username */
    tr_nearby_own_user(n, own);
    if (!tr_nearby_user_equal(user, own)) memcpy(user, own, sizeof(user));
    if (!tr_pairing_open(n, &j->pair, to->id, name, type, user)) return "Pairing could not be started.";
    j->pair.pub.automatic = true;
    const char *why = NULL;
    pthread_mutex_lock(&n->mu);
    if (n->pair) {
        why = "Another pairing is running. Try again when it ends.";
    } else if (!tr_nearby_pause_begin(&n->passkey_pause, tr_nearby_tailnet_ms(n))) {
        why = "Several devices tried a wrong passkey. Automatic pairing is paused.";
    } else {
        n->pair = &j->pair;
        n->pairing = j->pair.pub;
    }
    pthread_mutex_unlock(&n->mu);
    return why;
}

/* Takes over `j`, also when it fails. `why`: why it cannot start at all. */
static bool start(tr_nearby_t *n, const char *device_id, job_t *j, const char *why, char out_pairing_id[17],
                  char *err, size_t err_cap) {
    if (!why) why = claim(n, device_id, j);
    if (!why) {
        /* Copied now: once the worker runs, the job is its own. */
        memcpy(out_pairing_id, j->pair.pub.id, 17);
        if (tr_nearby_spawn(n, pair_main, j)) return true;
        out_pairing_id[0] = '\0';
        why = "Pairing could not be started.";
        pthread_mutex_lock(&n->mu);
        (void)tr_nearby_pause_end(&n->passkey_pause, false, tr_nearby_tailnet_ms(n), TR_NEARBY_PAUSE_LONGEST_MS);
        pthread_mutex_unlock(&n->mu);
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

bool tr_nearby_pair_account(tr_nearby_t *n, const char *device_id, char out_pairing_id[17], char *err,
                            size_t err_cap) {
    if (err_cap) err[0] = '\0';
    out_pairing_id[0] = '\0';
    job_t *j = calloc(1, sizeof(*j));
    const char *why = j ? NULL : "Not enough memory.";
    tr_nearby_account_t account;
    if (j) {
        j->owner = n;
        j->pair.stop_fd = -1;
        if (n->trust && tr_nearby_trust_account(n->trust, &account)) {
            memcpy(j->secret, account.secret, sizeof(account.secret));
            j->verifier = account.verifier;
            OPENSSL_cleanse(&account, sizeof(account));
        } else {
            why = "Set a username and passkey first.";
        }
    }
    return start(n, device_id, j, why, out_pairing_id, err, err_cap);
}
