#include "tr_nearby_pair_internal.h"

#include <stdio.h>
#include <string.h>
#include <sys/eventfd.h>

#include <openssl/crypto.h>
#include <openssl/rand.h>

/* Pairing: B, which is asked. */

/* From here on an incoming request is the pairing that runs. It takes over the id of our own
 * request when it replaces that, as its owner waits for exactly this. */
static const char *take_place(tr_nearby_t *n, tr_nearby_pair_t *p) {
    if (!tr_nearby_welcomes(n, p->pub.peer_id)) return "hidden"; /* no longer, since it connected */
    pthread_mutex_lock(&n->mu);
    bool ok = tr_pairing_has_room_locked(n, p->pub.peer_id);
    if (ok) {
        p->pub.incoming = !n->pair;
        if (n->pair) {
            memcpy(p->pub.id, n->pair->pub.id, sizeof(p->pub.id));
            (void)eventfd_write(n->pair->stop_fd, 1);
        }
        n->pair = p;
        p->pub.state = TR_NEARBY_PAIR_COMPARE; /* cannot be replaced itself */
    }
    pthread_mutex_unlock(&n->mu);
    if (!ok) return "busy";
    /* tr_nearby_set_who() ends only what it finds in this place, so look again. */
    return tr_nearby_welcomes(n, p->pub.peer_id) ? NULL : "hidden";
}

/* The last step: the owner may have changed their mind until this very moment. `verifier`: what
 * the peer proved to know, or NULL. */
static tr_pairing_end_t admit(tr_nearby_t *n, const tr_nearby_pair_t *p, const tr_nearby_verifier_t *verifier) {
    tr_nearby_paired_t d = tr_pairing_device(p);
    /* When our owner asked for this device too, hiding from others does not concern it. */
    switch (tr_nearby_trust_admit(n->trust, &d, verifier, !p->pub.incoming)) {
    case TR_NEARBY_ADMITTED:
        return (tr_pairing_end_t){0};
    case TR_NEARBY_NOT_WELCOME:
        return tr_pairing_ended("hidden", true);
    case TR_NEARBY_OTHER_PASSKEY:
        return tr_pairing_ended("passkey", true);
    default:
        return tr_pairing_ended("storage", true);
    }
}

static tr_pairing_end_t asked_compare(tr_nearby_t *n, tr_nearby_pair_t *p, tr_nearby_tls_t *t,
                                      const uint8_t commit[TR_NEARBY_HASH_LEN]) {
    tr_nearby_step_t mine = {.kind = TR_NEARBY_STEP_NONCE}, theirs;
    if (RAND_bytes(mine.hash, sizeof(mine.hash)) != 1) return tr_pairing_ended("storage", true);
    tr_pairing_end_t end = tr_pairing_say(t, &mine);
    if (!end.reason[0]) end = tr_pairing_hear(t, TR_NEARBY_STEP_REVEAL, &theirs);
    if (end.reason[0]) return end;
    if (!tr_nearby_commit_check(commit, p->pub.peer_id, n->identity.id, theirs.hash) ||
        !tr_pairing_set_number(n, p, p->pub.peer_id, n->identity.id, theirs.hash, mine.hash)) {
        return tr_pairing_ended("invalid", true);
    }
    const char *why = take_place(n, p);
    if (why) return tr_pairing_ended(why, true);
    end = tr_pairing_compare(n, p, t);
    return end.reason[0] ? end : admit(n, p, NULL);
}

static tr_pairing_end_t asked_passkey(tr_nearby_t *n, tr_nearby_pair_t *p, tr_nearby_tls_t *t,
                                      const tr_nearby_verifier_t *verifier, const uint8_t a[TR_NEARBY_SRP_LEN],
                                      bool *right) {
    tr_nearby_srp_t side;
    if (!tr_nearby_srp_begin_b(&side, verifier, NULL)) return tr_pairing_ended("storage", true);
    tr_nearby_step_t challenge = {.kind = TR_NEARBY_STEP_CHALLENGE}, proof;
    tr_nearby_step_t paired = {.kind = TR_NEARBY_STEP_PAIRED};
    memcpy(challenge.salt, verifier->salt, sizeof(challenge.salt));
    memcpy(challenge.b, side.pub, sizeof(challenge.b));
    tr_pairing_end_t end = tr_pairing_say(t, &challenge);
    if (!end.reason[0]) end = tr_pairing_hear(t, TR_NEARBY_STEP_PROOF, &proof);
    if (!end.reason[0]) {
        *right = tr_nearby_srp_finish_b(&side, p->pub.peer_id, n->identity.id, verifier, a, proof.hash, paired.hash);
        if (!*right) end = tr_pairing_ended("passkey", true);
    }
    tr_nearby_srp_wipe(&side);
    const char *why = end.reason[0] ? NULL : take_place(n, p);
    if (why) end = tr_pairing_ended(why, true);
    t->stop_fd[1] = -1; /* too late to cancel */
    if (!end.reason[0]) end = admit(n, p, verifier);
    /* Paired from here on: should this get lost, the other device simply asks again. */
    if (!end.reason[0]) (void)tr_pairing_say(t, &paired);
    OPENSSL_cleanse(&paired, sizeof(paired));
    return end;
}

/* Starts an attempt that counts as failed until it is known to be none. Attempts are counted
 * before they show anything: somebody who relays another pairing to its owner could otherwise
 * try numbers in secret until one happens to match. `verifier`: of the passkey, or NULL. */
static bool begin_attempt(tr_nearby_t *n, tr_nearby_pause_t *pause, const tr_nearby_verifier_t *verifier) {
    pthread_mutex_lock(&n->mu);
    if (verifier && memcmp(n->pause_salt, verifier->salt, sizeof(n->pause_salt)) != 0) {
        tr_nearby_pause_forget(pause); /* a new passkey: what was tried before says nothing about it */
        memcpy(n->pause_salt, verifier->salt, sizeof(n->pause_salt));
    }
    bool ok = tr_nearby_pause_begin(pause, tr_nearby_tailnet_ms(n));
    pthread_mutex_unlock(&n->mu);
    return ok;
}

static tr_pairing_end_t by_number(tr_nearby_t *n, tr_nearby_pair_t *p, tr_nearby_tls_t *t, uint32_t addr,
                                  const uint8_t commit[TR_NEARBY_HASH_LEN]) {
    if (!begin_attempt(n, &n->number_pause, NULL)) return tr_pairing_ended("limit", true);
    tr_pairing_end_t end = asked_compare(n, p, t, commit);
    pthread_mutex_lock(&n->mu);
    bool decided = !end.reason[0] || p->answer == TR_NEARBY_ANSWER_NO || strcmp(end.reason, "cancelled") == 0;
    (void)tr_nearby_pause_end(&n->number_pause, !decided, tr_nearby_tailnet_ms(n), TR_NEARBY_GUARD_WINDOW_MS);
    if (p->answer != TR_NEARBY_ANSWER_YES) tr_nearby_guard_strike(&n->guard, addr, tr_nearby_now_ms());
    pthread_mutex_unlock(&n->mu);
    return end;
}

static tr_pairing_end_t by_passkey(tr_nearby_t *n, tr_nearby_pair_t *p, tr_nearby_tls_t *t, uint32_t addr,
                                   const uint8_t a[TR_NEARBY_SRP_LEN]) {
    tr_nearby_verifier_t verifier;
    if (!tr_nearby_trust_verifier(n->trust, &verifier)) return tr_pairing_ended("nopasskey", true);
    tr_pairing_end_t end = tr_pairing_ended("limit", true);
    if (!tr_nearby_srp_public_valid(a)) {
        end = tr_pairing_ended("invalid", true);
    } else if (begin_attempt(n, &n->passkey_pause, &verifier)) {
        bool right = false;
        end = asked_passkey(n, p, t, &verifier, a, &right);
        pthread_mutex_lock(&n->mu);
        bool paused = tr_nearby_pause_end(&n->passkey_pause, !right, tr_nearby_tailnet_ms(n), TR_NEARBY_PAUSE_LONGEST_MS);
        if (!right) tr_nearby_guard_strike(&n->guard, addr, tr_nearby_now_ms());
        pthread_mutex_unlock(&n->mu);
        if (paused && n->on_passkey_pause) n->on_passkey_pause(n->user);
    }
    OPENSSL_cleanse(&verifier, sizeof(verifier));
    return end;
}

void tr_nearby_pair_asked(tr_nearby_t *n, tr_nearby_tls_t *t, const char *peer_id, uint32_t addr,
                          const char *json, size_t len, const char *refusal) {
    tr_nearby_pair_ask_t ask = {0};
    tr_nearby_pair_t p = {.stop_fd = -1, .answer_fd = -1};
    if (!refusal && !tr_nearby_pair_parse(json, len, &ask)) refusal = "invalid";
    if (!refusal && tr_pairing_list_full(n, peer_id)) refusal = "storage";
    if (!refusal && !tr_pairing_has_room(n, peer_id)) refusal = "busy";
    if (!refusal && !tr_pairing_open(n, &p, peer_id, ask.name, ask.device)) refusal = "busy";
    tr_pairing_end_t end;
    p.pub.incoming = true;
    if (refusal) {
        end = tr_pairing_ended(refusal, true);
    } else {
        t->stop_fd[1] = p.stop_fd;
        end = ask.passkey ? by_passkey(n, &p, t, addr, ask.a) : by_number(n, &p, t, addr, ask.commit);
    }
    tr_pairing_conclude(n, &p, t, end);
}
