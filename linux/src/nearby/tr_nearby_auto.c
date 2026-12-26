#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>

/* The devices of one account pair by themselves, and the account and removals that end
 * pairings. */

#define ASK_AFTER_MS 15000 /* before the device with the larger id asks */
#define BUSY_MS 5000
#define BACKOFF_MS 60000
#define BACKOFF_MAX_MS (15 * 60000)
#define CHECK_MS 5000
#define UNPAIR_MS 5000

/* ---- rules ---- */

int tr_nearby_auto_next(const tr_nearby_candidate_t *c, size_t count, const char *own_id, int64_t now_ms) {
    for (size_t i = 0; i < count; ++i) {
        if (c[i].stopped || !c[i].seen_ms || now_ms < c[i].not_before_ms) continue;
        if (strcmp(own_id, c[i].id) < 0 || now_ms - c[i].seen_ms >= ASK_AFTER_MS) return (int)i;
    }
    return -1;
}

static bool is(const char *reason, const char *a) { return strcmp(reason, a) == 0; }

void tr_nearby_auto_result(tr_nearby_candidate_t *c, const char *reason, bool proof_sent, int64_t now_ms) {
    if (!reason[0]) {
        c->stopped = c->mismatch = false;
        c->not_before_ms = c->wait_ms = 0;
    } else if (proof_sent || is(reason, "passkey") || is(reason, "nopasskey") || is(reason, "identity") ||
               is(reason, "version")) {
        c->stopped = true;
        c->mismatch = c->mismatch || is(reason, "passkey");
    } else if (is(reason, "busy") || is(reason, "cancelled")) { /* cancelled: theirs went first */
        c->not_before_ms = now_ms + BUSY_MS;
    } else {
        c->wait_ms = c->wait_ms ? c->wait_ms * 2 : BACKOFF_MS;
        if (c->wait_ms > BACKOFF_MAX_MS) c->wait_ms = BACKOFF_MAX_MS;
        c->not_before_ms = now_ms + c->wait_ms;
    }
}

/* ---- the record of each device ---- */

/* With the lock held; NULL when there is no room. A device that is listed keeps its place. */
static tr_nearby_candidate_t *record_locked(tr_nearby_t *n, const char *id) {
    for (size_t i = 0; i < n->candidate_count; ++i) {
        if (strcmp(n->candidates[i].id, id) == 0) return &n->candidates[i];
    }
    tr_nearby_candidate_t *c = NULL;
    if (n->candidate_count < TR_NEARBY_DEVICES_MAX) {
        c = &n->candidates[n->candidate_count++];
    } else {
        for (size_t i = 0; i < n->candidate_count && !c; ++i) {
            if (!tr_nearby_listed_locked(n, n->candidates[i].id)) c = &n->candidates[i];
        }
    }
    if (c) {
        *c = (tr_nearby_candidate_t){0};
        snprintf(c->id, sizeof(c->id), "%s", id);
    }
    return c;
}

void tr_nearby_auto_done(tr_nearby_t *n, const char *peer_id, const char *reason, bool proof_sent) {
    pthread_mutex_lock(&n->mu);
    tr_nearby_candidate_t *c = record_locked(n, peer_id);
    if (c) tr_nearby_auto_result(c, reason, proof_sent, tr_nearby_tailnet_ms(n));
    pthread_mutex_unlock(&n->mu);
}

void tr_nearby_auto_wake(tr_nearby_t *n) { (void)eventfd_write(n->auto_wake_fd, 1); }

/* ---- the thread ---- */

/* Asks the next device, if one is due. Returns how long to sleep; -1: until woken. */
static int step(tr_nearby_t *n) {
    char own[64];
    tr_nearby_own_user(n, own);
    if (!own[0]) return -1;
    tr_nearby_device_t list[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(n, list, TR_NEARBY_DEVICES_MAX), candidates = 0;
    bool full = false;
    tr_nearby_paired_t paired[TR_NEARBY_PAIRED_MAX];
    if (tr_nearby_trust_list(n->trust, paired) == TR_NEARBY_PAIRED_MAX) full = true;

    char id[TR_NEARBY_ID_LEN + 1] = "";
    pthread_mutex_lock(&n->mu);
    int64_t now = tr_nearby_tailnet_ms(n);
    bool is_candidate[TR_NEARBY_DEVICES_MAX] = {false};
    for (size_t i = 0; !full && i < count; ++i) {
        if (list[i].paired || list[i].removed || !tr_nearby_user_equal(list[i].user, own)) continue;
        tr_nearby_candidate_t *c = record_locked(n, list[i].id);
        if (!c) continue;
        is_candidate[c - n->candidates] = true;
        if (!c->seen_ms) c->seen_ms = now;
        candidates += !c->stopped;
    }
    for (size_t i = 0; i < n->candidate_count; ++i) {
        if (!is_candidate[i]) n->candidates[i].seen_ms = 0;
    }
    if (!n->pair && now >= n->passkey_pause.until) {
        int next = tr_nearby_auto_next(n->candidates, n->candidate_count, n->identity.id, now);
        if (next >= 0) memcpy(id, n->candidates[next].id, sizeof(id));
    }
    pthread_mutex_unlock(&n->mu);

    char pairing[17], err[320];
    if (id[0] && !tr_nearby_pair_account(n, id, pairing, err, sizeof(err))) {
        tr_nearby_auto_done(n, id, "busy", false);
    }
    return candidates ? CHECK_MS : -1;
}

void *tr_nearby_auto_main(void *arg) {
    tr_nearby_t *n = arg;
    for (;;) {
        int sleep = step(n);
        struct pollfd p[2] = {{.fd = n->stop_fd, .events = POLLIN}, {.fd = n->auto_wake_fd, .events = POLLIN}};
        (void)poll(p, 2, sleep);
        if (p[0].revents) break;
        if (p[1].revents) {
            eventfd_t drained;
            (void)eventfd_read(n->auto_wake_fd, &drained);
        }
    }
    tr_nearby_worker_done(n);
    return NULL;
}

/* ---- the account and removals ---- */

typedef struct {
    tr_nearby_t *owner;
    tr_nearby_target_t target;
    bool left;
} unpair_t;

/* Best effort: one try, and nothing is retried. */
static void *unpair_main(void *arg) {
    unpair_t *u = arg;
    tr_nearby_t *n = u->owner;
    tr_nearby_tls_t t = {.fd = -1, .stop_fd = {n->stop_fd, -1}};
    bool via_tailnet;
    if (!tr_nearby_reach(n, &u->target, &t, &via_tailnet) &&
        tr_nearby_frame_write(&t, tr_nearby_unpair_build(u->left), UNPAIR_MS) == TR_NEARBY_IO_OK) {
        char *json = NULL;
        size_t len = 0;
        (void)tr_nearby_frame_read(&t, &json, &len, tr_nearby_now_ms() + UNPAIR_MS);
        free(json);
    }
    tr_nearby_tls_close(&t, false);
    free(u);
    tr_nearby_worker_done(n);
    return NULL;
}

/* `left`: this device goes; otherwise that one was removed. */
static void tell(tr_nearby_t *n, const char *id, bool left) {
    unpair_t *u = calloc(1, sizeof(*u));
    char name[64], type[8], user[64];
    if (u && tr_nearby_target(n, id, &u->target, name, type, user)) {
        u->owner = n;
        u->left = left;
        if (tr_nearby_spawn(n, unpair_main, u)) return;
    }
    free(u);
}

bool tr_nearby_set_account(tr_nearby_t *n, const tr_nearby_account_t *account) {
    if (!n->trust) return false;
    tr_nearby_paired_t paired[TR_NEARBY_PAIRED_MAX];
    size_t count = tr_nearby_trust_list(n->trust, paired);
    if (!tr_nearby_trust_set_account(n->trust, account)) return false;
    pthread_mutex_lock(&n->mu);
    n->candidate_count = 0; /* what was tried before says nothing about this account */
    tr_nearby_pause_forget(&n->passkey_pause);
    pthread_mutex_unlock(&n->mu);
    for (size_t i = 0; i < count; ++i) {
        tell(n, paired[i].id, true);
        if (n->on_unpaired) n->on_unpaired(n->user, paired[i].id, TR_NEARBY_PARTED_ACCOUNT);
    }
    tr_nearby_devices_changed(n);
    tr_nearby_auto_wake(n);
    (void)eventfd_write(n->wake_fd, 1); /* the announcement carries the username */
    tr_nearby_ble_wake(n);
    return true;
}

bool tr_nearby_unpair(tr_nearby_t *n, const char *device_id) {
    if (!n->trust) return false;
    bool paired = tr_nearby_trusts(n, device_id);
    pthread_mutex_lock(&n->mu);
    bool waits = false;
    for (size_t i = 0; device_id && i < TR_NEARBY_ACCESS_MAX; ++i) {
        const tr_nearby_request_t *r = &n->requests[i];
        waits = waits || (r->seq && !r->finished && strcmp(r->pub.peer_id, device_id) == 0);
    }
    pthread_mutex_unlock(&n->mu);
    if ((!paired && !waits) || !tr_nearby_trust_block(n->trust, device_id)) return false;
    (void)tr_nearby_access_drop(n, device_id);
    if (paired) {
        tell(n, device_id, false);
        if (n->on_unpaired) n->on_unpaired(n->user, device_id, TR_NEARBY_PARTED_HERE);
    }
    tr_nearby_devices_changed(n);
    tr_nearby_auto_wake(n);
    return true;
}

void tr_nearby_unpaired_by(tr_nearby_t *n, tr_nearby_tls_t *t, const char *peer_id, bool left, const char *refusal) {
    bool paired = tr_nearby_trust_remove(n->trust, peer_id);
    if (paired) {
        (void)tr_nearby_access_drop(n, peer_id);
        if (n->on_unpaired) n->on_unpaired(n->user, peer_id, left ? TR_NEARBY_PARTED_LEFT : TR_NEARBY_PARTED_THERE);
        tr_nearby_devices_changed(n);
        tr_nearby_auto_wake(n);
    }
    char *reply = !paired && refusal ? tr_nearby_reply_build("refuse", refusal, 0)
                                     : tr_nearby_reply_build("done", NULL, 0);
    (void)tr_nearby_frame_write(t, reply, UNPAIR_MS);
    tr_nearby_tls_close(t, true);
}
