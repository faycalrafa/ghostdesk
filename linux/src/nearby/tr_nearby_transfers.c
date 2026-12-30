#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include <openssl/rand.h>
#include <stdio.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#define PROGRESS_MS 200
#define SPEED_MS 500
#define WAITING_MAX 3

/* ---- transfer list ---- */

bool tr_nearby_busy_locked(const tr_nearby_t *n, const char *peer_id, uint32_t addr) {
    size_t waiting = 0;
    for (size_t i = 0; i < TR_NEARBY_TRANSFERS_MAX; ++i) {
        const tr_nearby_entry_t *e = &n->transfers[i];
        if (!e->seq || !e->pub.incoming || e->pub.state != TR_NEARBY_WAITING) continue;
        if (++waiting >= WAITING_MAX || e->addr == addr || strcmp(e->pub.peer_id, peer_id) == 0) {
            return true;
        }
    }
    for (size_t i = 0; i < TR_NEARBY_ACCESS_MAX; ++i) { /* requests to control count too */
        const tr_nearby_request_t *r = &n->requests[i];
        if (!r->seq || r->finished || !r->pub.incoming || r->pub.state != TR_NEARBY_ACCESS_WAITING) continue;
        if (++waiting >= WAITING_MAX || r->addr == addr || strcmp(r->pub.peer_id, peer_id) == 0) return true;
    }
    return false;
}

bool tr_nearby_request_busy(tr_nearby_t *n, const char *peer_id, uint32_t addr) {
    pthread_mutex_lock(&n->mu);
    bool busy = tr_nearby_busy_locked(n, peer_id, addr);
    pthread_mutex_unlock(&n->mu);
    return busy;
}

bool tr_nearby_random_id(char out[17]) {
    unsigned char raw[8];
    if (RAND_bytes(raw, sizeof(raw)) != 1) return false;
    for (size_t i = 0; i < sizeof(raw); ++i) snprintf(out + i * 2, 3, "%02x", raw[i]);
    return true;
}

tr_nearby_entry_t *tr_nearby_transfer_add(tr_nearby_t *n, const tr_nearby_transfer_t *init,
                                          uint32_t addr) {
    char id[17];
    snprintf(id, sizeof(id), "%s", init->id); /* one that goes on keeps its place */
    if (!id[0] && !tr_nearby_random_id(id)) return NULL;
    bool asks = init->incoming && init->state == TR_NEARBY_WAITING;
    tr_nearby_paired_t known;
    bool paired = n->trust && tr_nearby_trust_find(n->trust, init->peer_id, &known);
    int stop_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    int answer_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);

    pthread_mutex_lock(&n->mu);
    tr_nearby_entry_t *e = NULL;
    if (stop_fd >= 0 && answer_fd >= 0 && !(asks && tr_nearby_busy_locked(n, init->peer_id, addr))) {
        for (size_t i = 0; i < TR_NEARBY_TRANSFERS_MAX; ++i) {
            tr_nearby_entry_t *c = &n->transfers[i];
            if (c->seq && !c->finished) continue;
            if (c->seq && strcmp(c->pub.id, id) == 0) {
                e = c;
                break;
            }
            /* Free ones have seq 0. What still goes on is given up last. */
            const bool worse = e && c->seq && c->pub.state == TR_NEARBY_PAUSED && e->pub.state != TR_NEARBY_PAUSED;
            if (!e || (!worse && (c->seq < e->seq || (e->seq && e->pub.state == TR_NEARBY_PAUSED &&
                                                      c->pub.state != TR_NEARBY_PAUSED)))) {
                e = c;
            }
        }
    }
    if (e) {
        memset(e, 0, sizeof(*e));
        e->pub = *init;
        memcpy(e->pub.id, id, sizeof(id));
        if (paired) memcpy(e->pub.peer_name, known.name, sizeof(known.name));
        if (paired && known.user[0]) memcpy(e->pub.user, known.user, sizeof(known.user));
        e->seq = ++n->next_seq;
        e->addr = addr;
        e->stop_fd = stop_fd;
        e->answer_fd = answer_fd;
    }
    pthread_mutex_unlock(&n->mu);
    if (!e) {
        if (stop_fd >= 0) close(stop_fd);
        if (answer_fd >= 0) close(answer_fd);
    }
    return e;
}

/* Unlocks, then reports the entry's current content. */
static void unlock_and_report(tr_nearby_t *n, tr_nearby_entry_t *e) {
    tr_nearby_transfer_t copy = e->pub;
    pthread_mutex_unlock(&n->mu);
    if (n->on_change) n->on_change(n->user, &copy);
}

void tr_nearby_transfer_announce(tr_nearby_t *n, tr_nearby_entry_t *e) {
    pthread_mutex_lock(&n->mu);
    unlock_and_report(n, e);
}

void tr_nearby_transfer_activate(tr_nearby_t *n, tr_nearby_entry_t *e) {
    e->last_change_ms = tr_nearby_now_ms();
    pthread_mutex_lock(&n->mu);
    e->pub.state = TR_NEARBY_ACTIVE;
    e->pub.by[0] = '\0';
    e->told = e->pub.done;
    e->told_ms = e->last_change_ms;
    unlock_and_report(n, e);
}

void tr_nearby_transfer_progress(tr_nearby_t *n, tr_nearby_entry_t *e, uint64_t done) {
    int64_t now = tr_nearby_now_ms();
    pthread_mutex_lock(&n->mu);
    e->pub.done = done;
    if (now - e->told_ms >= SPEED_MS) {
        const double cur = (double)(done - e->told) * 1000.0 / (double)(now - e->told_ms);
        e->pub.speed = e->pub.speed > 0 ? 0.5 * e->pub.speed + 0.5 * cur : cur;
        e->told = done;
        e->told_ms = now;
    }
    if (now - e->last_change_ms < PROGRESS_MS) {
        pthread_mutex_unlock(&n->mu);
        return;
    }
    e->last_change_ms = now;
    unlock_and_report(n, e);
}

void tr_nearby_transfer_finish(tr_nearby_t *n, tr_nearby_entry_t *e, tr_nearby_tls_t *t,
                               tr_nearby_state_t state, const char *reason) {
    t->stop_fd[1] = -1; /* its number may be reused as soon as it closes */
    pthread_mutex_lock(&n->mu);
    close(e->stop_fd);
    close(e->answer_fd);
    e->stop_fd = e->answer_fd = -1;
    e->pub.state = state;
    e->pub.speed = 0;
    snprintf(e->pub.reason, sizeof(e->pub.reason), "%s", reason ? reason : "");
    e->finished = true;
    unlock_and_report(n, e);
}

static tr_nearby_entry_t *find_unfinished(tr_nearby_t *n, const char *id) {
    for (size_t i = 0; id && i < TR_NEARBY_TRANSFERS_MAX; ++i) {
        tr_nearby_entry_t *e = &n->transfers[i];
        if (e->seq && !e->finished && strcmp(e->pub.id, id) == 0) return e;
    }
    return NULL;
}

bool tr_nearby_answer(tr_nearby_t *n, const char *transfer_id, bool accept) {
    pthread_mutex_lock(&n->mu);
    tr_nearby_entry_t *e = find_unfinished(n, transfer_id);
    bool ok = e && e->pub.incoming && e->pub.state == TR_NEARBY_WAITING &&
              e->answer == TR_NEARBY_ANSWER_NONE;
    if (ok) {
        e->answer = accept ? TR_NEARBY_ANSWER_YES : TR_NEARBY_ANSWER_NO;
        (void)eventfd_write(e->answer_fd, 1);
    }
    pthread_mutex_unlock(&n->mu);
    return ok;
}

bool tr_nearby_transfer_stop(tr_nearby_t *n, const char *transfer_id, bool replaced) {
    pthread_mutex_lock(&n->mu);
    tr_nearby_entry_t *e = find_unfinished(n, transfer_id);
    if (e) {
        e->replaced = replaced;
        (void)eventfd_write(e->stop_fd, 1);
    }
    pthread_mutex_unlock(&n->mu);
    return e != NULL;
}

void tr_nearby_transfer_note(tr_nearby_t *n, tr_nearby_entry_t *e, const char *tid, const char *by, const char *where) {
    pthread_mutex_lock(&n->mu);
    if (tid) snprintf(e->pub.tid, sizeof(e->pub.tid), "%s", tid);
    if (by) snprintf(e->pub.by, sizeof(e->pub.by), "%s", by);
    if (where && !e->pub.where[0]) snprintf(e->pub.where, sizeof(e->pub.where), "%s", where);
    pthread_mutex_unlock(&n->mu);
}

void tr_nearby_transfer_set(tr_nearby_t *n, const char *id, tr_nearby_state_t state, const char *by) {
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < TR_NEARBY_TRANSFERS_MAX; ++i) {
        tr_nearby_entry_t *e = &n->transfers[i];
        if (!e->seq || !e->finished || strcmp(e->pub.id, id) != 0) continue;
        e->pub.state = state;
        snprintf(e->pub.by, sizeof(e->pub.by), "%s", by);
        unlock_and_report(n, e);
        return;
    }
    pthread_mutex_unlock(&n->mu);
}

size_t tr_nearby_transfers(tr_nearby_t *n, tr_nearby_transfer_t *out, size_t cap) {
    size_t count = 0;
    uint64_t below = UINT64_MAX;
    pthread_mutex_lock(&n->mu);
    while (count < cap) {
        const tr_nearby_entry_t *next = NULL;
        for (size_t i = 0; i < TR_NEARBY_TRANSFERS_MAX; ++i) {
            const tr_nearby_entry_t *e = &n->transfers[i];
            if (e->seq && e->seq < below && (!next || e->seq > next->seq)) next = e;
        }
        if (!next) break;
        out[count++] = next->pub;
        below = next->seq;
    }
    pthread_mutex_unlock(&n->mu);
    return count;
}
