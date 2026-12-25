#include "tr_nearby_pair_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

/* Pairing: what both sides do. */

static const tr_pairing_end_t k_paired = {0};

tr_pairing_end_t tr_pairing_ended(const char *reason, bool tell) {
    tr_pairing_end_t out = {.tell = tell};
    snprintf(out.reason, sizeof(out.reason), "%s", reason);
    return out;
}

tr_pairing_end_t tr_pairing_broken_off(tr_nearby_io_t io) {
    if (io == TR_NEARBY_IO_STOPPED) return tr_pairing_ended("cancelled", true);
    if (io == TR_NEARBY_IO_TIMEOUT) return tr_pairing_ended("timeout", true);
    return io == TR_NEARBY_IO_BAD ? tr_pairing_ended("invalid", true) : tr_pairing_ended("connection", false);
}

/* ---- the pairing that runs ---- */

bool tr_pairing_open(tr_nearby_t *n, tr_nearby_pair_t *p, const char *peer_id, const char *name, const char *type,
                     const char *user) {
    tr_nearby_paired_t known; /* keeps its name when it pairs again */
    if (n->trust && tr_nearby_trust_find(n->trust, peer_id, &known)) {
        name = known.name;
        if (!user[0]) user = known.user;
    }
    *p = (tr_nearby_pair_t){.stop_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)};
    snprintf(p->pub.peer_id, sizeof(p->pub.peer_id), "%s", peer_id);
    snprintf(p->pub.peer_name, sizeof(p->pub.peer_name), "%s", name[0] ? name : "GhostDesk");
    snprintf(p->pub.peer_type, sizeof(p->pub.peer_type), "%s", type);
    snprintf(p->pub.user, sizeof(p->pub.user), "%s", user);
    return p->stop_fd >= 0 && tr_nearby_random_id(p->pub.id);
}

void tr_pairing_close(tr_nearby_pair_t *p) {
    if (p->stop_fd >= 0) close(p->stop_fd);
    p->stop_fd = -1;
}

bool tr_pairing_has_room_locked(const tr_nearby_t *n, const char *peer_id) {
    const tr_nearby_pair_t *now = n->pair;
    return !now || (!now->pub.incoming && now->pub.state == TR_NEARBY_PAIR_CONNECTING &&
                    strcmp(now->pub.peer_id, peer_id) == 0 && strcmp(n->identity.id, peer_id) > 0);
}

bool tr_pairing_has_room(tr_nearby_t *n, const char *peer_id) {
    pthread_mutex_lock(&n->mu);
    bool ok = tr_pairing_has_room_locked(n, peer_id);
    pthread_mutex_unlock(&n->mu);
    return ok;
}

void tr_pairing_set_state(tr_nearby_t *n, tr_nearby_pair_t *p, tr_nearby_pair_state_t state, const char *reason) {
    pthread_mutex_lock(&n->mu);
    bool current = n->pair == p;
    p->pub.state = state;
    snprintf(p->pub.reason, sizeof(p->pub.reason), "%s", reason);
    tr_nearby_pairing_t copy = p->pub;
    if (current) n->pairing = copy;
    if (current && state >= TR_NEARBY_PAIR_PAIRED) n->pair = NULL;
    pthread_mutex_unlock(&n->mu);
    if (current && n->on_pairing) n->on_pairing(n->user, &copy);
}

void tr_pairing_conclude(tr_nearby_t *n, tr_nearby_pair_t *p, tr_nearby_tls_t *t, tr_pairing_end_t end) {
    t->stop_fd[1] = -1; /* cancelling must not keep the peer from being told */
    pthread_mutex_lock(&n->mu);
    bool replaced = !p->pub.incoming && n->pair != p;
    pthread_mutex_unlock(&n->mu);
    if (end.reason[0]) {
        tr_pairing_set_state(n, p, TR_NEARBY_PAIR_FAILED, end.reason);
        const char *said = strcmp(end.reason, "cancelled") == 0 ? "declined" : end.reason;
        if (end.tell && !replaced && t->ssl) {
            (void)tr_nearby_frame_write(t, tr_nearby_reply_build("refuse", said, 0), TR_PAIRING_STEP_MS);
        }
    } else {
        tr_pairing_set_state(n, p, TR_NEARBY_PAIR_PAIRED, "");
    }
    tr_pairing_close(p); /* nobody finds them any more */
    tr_nearby_tls_close(t, true);
}

static bool runs_locked(const tr_nearby_t *n, const char *id) {
    return id && n->pair && strcmp(n->pair->pub.id, id) == 0;
}

bool tr_nearby_pair_cancel(tr_nearby_t *n, const char *pairing_id) {
    pthread_mutex_lock(&n->mu);
    bool ok = runs_locked(n, pairing_id);
    if (ok) (void)eventfd_write(n->pair->stop_fd, 1);
    pthread_mutex_unlock(&n->mu);
    return ok;
}

bool tr_nearby_pairing(tr_nearby_t *n, tr_nearby_pairing_t *out) {
    pthread_mutex_lock(&n->mu);
    *out = n->pairing;
    pthread_mutex_unlock(&n->mu);
    return out->id[0] != '\0';
}

/* ---- both sides ---- */

bool tr_pairing_list_full(tr_nearby_t *n, const char *peer_id) {
    tr_nearby_paired_t all[TR_NEARBY_PAIRED_MAX];
    return tr_nearby_trust_list(n->trust, all) == TR_NEARBY_PAIRED_MAX && !tr_nearby_trusts(n, peer_id);
}

tr_nearby_paired_t tr_pairing_device(const tr_nearby_pair_t *p) {
    tr_nearby_paired_t d = {.since = (int64_t)time(NULL)};
    memcpy(d.id, p->pub.peer_id, sizeof(d.id));
    memcpy(d.name, p->pub.peer_name, sizeof(d.name));
    memcpy(d.type, p->pub.peer_type, sizeof(d.type));
    memcpy(d.user, p->pub.user, sizeof(d.user));
    return d;
}

tr_pairing_end_t tr_pairing_say(tr_nearby_tls_t *t, const tr_nearby_step_t *step) {
    tr_nearby_io_t io = tr_nearby_frame_write(t, tr_nearby_step_build(step), TR_PAIRING_STEP_MS);
    return io == TR_NEARBY_IO_OK ? k_paired : tr_pairing_broken_off(io);
}

tr_pairing_end_t tr_pairing_hear(tr_nearby_tls_t *t, tr_nearby_step_kind_t kind, tr_nearby_step_t *out) {
    char *json = NULL;
    size_t len = 0;
    tr_nearby_io_t io = tr_nearby_frame_read(t, &json, &len, tr_nearby_now_ms() + TR_PAIRING_STEP_MS);
    if (io != TR_NEARBY_IO_OK) return tr_pairing_broken_off(io);
    tr_nearby_reply_t r;
    tr_pairing_end_t end = tr_pairing_ended("invalid", true);
    if (tr_nearby_step_parse(json, len, out)) {
        if (out->kind == kind) end = k_paired;
    } else if (tr_nearby_reply_parse(json, len, &r) && strcmp(r.type, "refuse") == 0) {
        end = tr_pairing_ended(r.reason[0] ? r.reason : "invalid", false);
    }
    free(json);
    return end;
}
