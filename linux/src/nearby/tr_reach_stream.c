#define TR_NEARBY_INTERNAL
#define TR_REACH_INTERNAL
#include "tr_reach.h"
#include "tr_nearby_channel_bt.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

/* The streams inside a `reach` channel: one pump thread for each channel. */

#define BACKLOG_MAX (1u << 20)
#define QUEUED_MAX 400 /* a channel holds 512 packets */
#define BUSY_MS 10
#define IDLE_MS 200

reach_link_t *tr_reach_link_locked(struct tr_reach *r, const char *device) {
    for (size_t i = 0; i < REACH_LINKS_MAX; ++i) {
        reach_link_t *l = r->links[i];
        if (l && !l->dead && !l->dup && strcmp(l->device, device) == 0) return l;
    }
    return NULL;
}

reach_link_t *tr_reach_link_of_locked(struct tr_reach *r, const tr_nearby_channel_t *c) {
    for (size_t i = 0; i < REACH_LINKS_MAX; ++i) {
        if (r->links[i] && r->links[i]->ch == c) return r->links[i];
    }
    return NULL;
}

void tr_reach_wake(const reach_link_t *l) { (void)eventfd_write(l->wake_fd, 1); }

void tr_reach_link_unref_locked(reach_link_t *l) {
    if (--l->refs > 0) return;
    close(l->wake_fd);
    tr_nearby_channel_unref(l->ch);
    free(l);
}

int tr_reach_slot_locked(const reach_link_t *l) {
    for (int i = 0; i < REACH_STREAMS_MAX; ++i) {
        if (l->st[i].state == REACH_FREE) return i;
    }
    return -1;
}

void tr_reach_say_locked(reach_link_t *l, const char *type, uint32_t s, const char *key, const char *value) {
    tr_jb_t jb;
    tr_jb_init(&jb, 128);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", type);
    tr_jb_kv_uint(&jb, "s", s);
    if (key) tr_jb_kv_str(&jb, key, value);
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(l->ch, &jb);
}

static void say_more(reach_link_t *l, uint32_t s, size_t bytes) {
    tr_jb_t jb;
    tr_jb_init(&jb, 64);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", "more");
    tr_jb_kv_uint(&jb, "s", s);
    tr_jb_kv_uint(&jb, "n", bytes);
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(l->ch, &jb);
}

static void drop_held(reach_stream_t *st) {
    while (st->head) {
        reach_chunk_t *c = st->head;
        st->head = c->next;
        free(c);
    }
    st->tail = NULL;
    st->held = 0;
}

void tr_reach_release_locked(reach_stream_t *st) {
    drop_held(st);
    if (st->fd >= 0) close(st->fd);
    *st = (reach_stream_t){.fd = -1};
}

/* Both halves of a passed-on stream; `why` goes to the one that has not said shut. */
static void end_pair_locked(reach_link_t *l, reach_stream_t *st, const char *why) {
    reach_link_t *other = st->other;
    reach_stream_t *p = &other->st[st->other_at];
    if (!st->gone && !l->dead) tr_reach_say_locked(l, "shut", st->s, "why", why);
    if (!p->gone && !other->dead) tr_reach_say_locked(other, "shut", p->s, "why", why);
    tr_reach_release_locked(p);
    tr_reach_release_locked(st);
    tr_reach_wake(other);
}

void tr_reach_link_end_locked(reach_link_t *l) {
    l->dead = true;
    for (int i = 0; i < REACH_STREAMS_MAX; ++i) {
        reach_stream_t *st = &l->st[i];
        if (st->state == REACH_FREE || st->state == REACH_DEAD) continue;
        if (st->other) {
            end_pair_locked(l, st, "gone");
        } else if (st->state == REACH_OPENING) { /* a dial waits */
            close(st->fd);
            st->fd = -1;
            st->state = REACH_DEAD;
            st->error = ENOENT;
        } else {
            tr_reach_release_locked(st);
        }
    }
    tr_reach_wake(l);
    pthread_cond_broadcast(&l->r->changed);
}

static bool may_send(reach_link_t *l) {
    size_t backlog = tr_nearby_channel_backlog(l->ch);
    if (backlog == 0) l->queued = 0;
    return backlog < BACKLOG_MAX && l->queued < QUEUED_MAX;
}

static bool send_data(reach_link_t *l, uint32_t s, uint8_t *frame, size_t len) {
    for (int i = 0; i < 4; ++i) frame[i] = (uint8_t)(s >> (24 - 8 * i));
    l->queued++;
    return tr_nearby_channel_send(l->ch, REACH_DATA, frame, len + 4, false);
}

/* `len` bytes of `st` were given out. */
static void took(reach_link_t *l, reach_stream_t *st, size_t len) {
    st->held -= len;
    st->taken += len;
    reach_chunk_t *c = st->head;
    c->off += len;
    if (c->off == c->len) {
        st->head = c->next;
        if (!st->head) st->tail = NULL;
        free(c);
    }
    if (st->taken >= REACH_MORE && !st->gone) {
        say_more(l, st->s, st->taken);
        st->taken = 0;
    }
}

/* A stream that ends at a socket here. True when bytes moved. */
static bool turn_local(reach_link_t *l, reach_stream_t *st, uint8_t *frame, short *events) {
    bool moved = false;
    if (st->dgram) {
        if (st->gone) tr_reach_release_locked(st);
        return false;
    }
    if (st->head) {
        ssize_t w = send(st->fd, st->head->data + st->head->off, st->head->len - st->head->off,
                         MSG_DONTWAIT | MSG_NOSIGNAL);
        if (w > 0) {
            took(l, st, (size_t)w);
            moved = true;
        } else if (w < 0 && (errno == EAGAIN || errno == EINTR)) {
            *events |= POLLOUT;
        } else { /* nobody reads there any more; what was written is still to be sent */
            while (st->head) took(l, st, st->head->len - st->head->off);
        }
    }
    if (st->gone) {
        if (!st->head) tr_reach_release_locked(st);
        return moved;
    }
    if (st->unconfirmed >= REACH_WINDOW || !may_send(l)) return moved;
    size_t room = REACH_WINDOW - st->unconfirmed;
    ssize_t r = recv(st->fd, frame + 4, room < REACH_CHUNK ? room : REACH_CHUNK, MSG_DONTWAIT);
    if (r > 0) {
        st->unconfirmed += (size_t)r;
        (void)send_data(l, st->s, frame, (size_t)r);
        return true;
    }
    if (r < 0 && (errno == EAGAIN || errno == EINTR)) {
        *events |= POLLIN;
    } else {
        tr_reach_say_locked(l, "shut", st->s, "why", "ended");
        tr_reach_release_locked(st);
    }
    return moved;
}

/* A passed-on stream: sends on `l` what the partner holds. `busy`: to look again soon. */
static bool turn_passed(reach_link_t *l, reach_stream_t *st, uint8_t *frame, bool *busy) {
    reach_stream_t *p = &st->other->st[st->other_at];
    if (st->gone) {
        if (p->gone) end_pair_locked(l, st, "ended");
        return false;
    }
    if (!p->head) {
        if (p->gone) end_pair_locked(l, st, "ended");
        return false;
    }
    if (st->unconfirmed >= REACH_WINDOW) return false;
    size_t len = p->head->len - p->head->off, room = REACH_WINDOW - st->unconfirmed;
    if (len > room) len = room;
    if (len > REACH_CHUNK) len = REACH_CHUNK;
    if (!may_send(l)) {
        *busy = true;
        return false;
    }
    /* One bucket for both directions: that of the side that asked for the stream. */
    bool asked_here = (st->s & 1) != (l->next_s & 1);
    if (st->limited && !(len = tr_reach_tokens_locked(asked_here ? l : st->other, len))) {
        *busy = true;
        return false;
    }
    memcpy(frame + 4, p->head->data + p->head->off, len);
    st->unconfirmed += len;
    st->bytes += len;
    (void)send_data(l, st->s, frame, len);
    took(st->other, p, len);
    return true;
}

void *tr_reach_pump(void *arg) {
    reach_link_t *l = arg;
    struct tr_reach *r = l->r;
    tr_nearby_t *n = r->n;
    uint8_t *frame = malloc(REACH_CHUNK + 4);
    if (!frame) tr_nearby_channel_close(l->ch, "ended");
    pthread_mutex_lock(&r->mu);
    while (!l->dead) {
        struct pollfd p[1 + REACH_STREAMS_MAX] = {{.fd = l->wake_fd, .events = POLLIN}};
        bool moved = false, busy = false;
        nfds_t count = 1;
        for (int i = 0; frame && i < REACH_STREAMS_MAX; ++i) {
            reach_stream_t *st = &l->st[i];
            if (st->state != REACH_OPEN) continue;
            short events = 0;
            if (st->other) {
                moved = turn_passed(l, st, frame, &busy) || moved;
            } else {
                moved = turn_local(l, st, frame, &events) || moved;
                if (!may_send(l)) busy = true;
            }
            if (events && st->fd >= 0) p[count++] = (struct pollfd){.fd = st->fd, .events = events};
        }
        pthread_mutex_unlock(&r->mu);
        (void)poll(p, count, moved ? 0 : busy ? BUSY_MS : IDLE_MS);
        if (p[0].revents) {
            eventfd_t drained;
            (void)eventfd_read(l->wake_fd, &drained);
        }
        pthread_mutex_lock(&r->mu);
    }
    tr_reach_link_unref_locked(l);
    pthread_mutex_unlock(&r->mu);
    free(frame);
    tr_nearby_worker_done(n);
    return NULL;
}

static int stream_of(const reach_link_t *l, uint32_t s) {
    for (int i = 0; i < REACH_STREAMS_MAX; ++i) {
        if (l->st[i].state != REACH_FREE && l->st[i].s == s) return i;
    }
    return -1;
}

/* The socket here closes: whoever waits at its other end sees the end. */
void tr_reach_dgram_mark_locked(reach_stream_t *st) {
    st->dgram = true;
    if (st->fd >= 0) close(st->fd);
    st->fd = -1;
}

void tr_reach_data(struct tr_reach *r, tr_nearby_channel_t *c, uint8_t kind, const uint8_t *data, size_t len) {
    if (len <= 4 || len - 4 > (kind == REACH_DGRAM ? REACH_DGRAM_MAX : REACH_CHUNK)) return;
    uint32_t s = (uint32_t)data[0] << 24 | (uint32_t)data[1] << 16 | (uint32_t)data[2] << 8 | data[3];
    tr_reach_dgram_fn give = NULL;
    void *user = NULL;
    char from[TR_NEARBY_ID_LEN + 1] = "";
    pthread_mutex_lock(&r->mu);
    reach_link_t *l = tr_reach_link_of_locked(r, c);
    int at = l ? stream_of(l, s) : -1;
    reach_stream_t *st = at >= 0 ? &l->st[at] : NULL;
    if (!st || st->state != REACH_OPEN || st->gone) {
        /* nothing to carry it */
    } else if (kind == REACH_DGRAM) { /* droppable */
        uint8_t copy[4 + REACH_DGRAM_MAX];
        if (!st->other) { /* for us */
            tr_reach_dgram_mark_locked(st);
            give = r->dgram_fn;
            user = r->dgram_user;
            memcpy(from, st->peer, sizeof(from));
        } else {
            reach_stream_t *p = &st->other->st[st->other_at];
            memcpy(copy, data, len);
            for (int i = 0; i < 4; ++i) copy[i] = (uint8_t)(p->s >> (24 - 8 * i));
            p->bytes += len - 4;
            (void)tr_nearby_channel_send(st->other->ch, REACH_DGRAM, copy, len, true);
        }
    } else {
        reach_chunk_t *k = st->held + len - 4 <= REACH_WINDOW ? malloc(sizeof(*k) + len - 4) : NULL;
        if (k) {
            *k = (reach_chunk_t){.len = len - 4};
            memcpy(k->data, data + 4, len - 4);
            if (st->tail) st->tail->next = k;
            else st->head = k;
            st->tail = k;
            st->held += len - 4;
            tr_reach_wake(st->other ? st->other : l);
        } else if (st->other) { /* more than the window allows */
            end_pair_locked(l, st, "limit");
        } else {
            tr_reach_say_locked(l, "shut", st->s, "why", "limit");
            tr_reach_release_locked(st);
        }
    }
    pthread_mutex_unlock(&r->mu);
    if (give) give(user, from, data + 4, len - 4);
}

static int error_of(const char *why) {
    return strcmp(why, "gone") == 0 ? ENOENT : strcmp(why, "limit") == 0 ? EDQUOT : ECONNREFUSED;
}

static void answered_locked(reach_link_t *l, reach_stream_t *st, const char *type, const char *why) {
    if (strcmp(type, "ok") == 0) {
        if (st->state != REACH_OPENING) return;
        st->state = REACH_OPEN;
        if (st->other) { /* the far end took it: tell the one who asked */
            reach_stream_t *p = &st->other->st[st->other_at];
            p->state = REACH_OPEN;
            tr_reach_say_locked(st->other, "ok", p->s, NULL, NULL);
            tr_reach_wake(st->other);
        }
    } else if (st->state == REACH_OPENING) {
        if (st->other) {
            st->gone = true;
            end_pair_locked(l, st, tr_nearby_q_reason_ok(why) ? why : "ended");
        } else {
            close(st->fd);
            st->fd = -1;
            st->state = REACH_DEAD;
            st->error = error_of(why);
        }
    } else if (st->state == REACH_OPEN) {
        st->gone = true;
        if (st->other) tr_reach_wake(st->other);
    }
}

/* An `open` without `to`: the stream is for us. Returns the far end of the socket, or -1. */
static int take_locked(reach_link_t *l, uint32_t s, const char *from) {
    int at = tr_reach_slot_locked(l), pair[2];
    if (at < 0 || socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, pair) != 0) {
        tr_reach_say_locked(l, "shut", s, "why", "limit");
        return -1;
    }
    l->st[at] = (reach_stream_t){.state = REACH_OPEN, .s = s, .fd = pair[0]};
    snprintf(l->st[at].peer, sizeof(l->st[at].peer), "%s", from);
    tr_reach_say_locked(l, "ok", s, NULL, NULL);
    return pair[1];
}

static bool closer(tr_nearby_t *n, const char *id) { return tr_nearby_trusts(n, id) || tr_nearby_is_friend(n, id); }

void tr_reach_message(struct tr_reach *r, tr_nearby_channel_t *c, const tr_jv_t *m) {
    const char *type = tr_jv_str(tr_jv_get(m, "t"), "");
    int64_t s = tr_jv_i64(tr_jv_get(m, "s"), 0);
    if (s <= 0 || s > UINT32_MAX) return;
    const char *to = tr_jv_str(tr_jv_get(m, "to"), ""), *from = tr_jv_str(tr_jv_get(m, "from"), "");
    bool open = strcmp(type, "open") == 0, from_close = false, to_close = false;
    if (open && to[0]) { /* who both ends are, read before the lock */
        from_close = closer(r->n, tr_nearby_channel_device(c));
        to_close = closer(r->n, to);
    }
    int give = -1;
    uint32_t key = 0;
    pthread_mutex_lock(&r->mu);
    reach_link_t *l = tr_reach_link_of_locked(r, c);
    if (!l) {
        /* over */
    } else if (open) {
        /* The other side numbers upwards, with the parity that is not ours. */
        if ((uint32_t)s <= l->peer_s || (s & 1) == (l->next_s & 1)) {
            tr_reach_say_locked(l, "shut", (uint32_t)s, "why", "ended");
        } else {
            l->peer_s = (uint32_t)s;
            if (to[0] && from[0]) {
                tr_reach_say_locked(l, "shut", (uint32_t)s, "why", "limit");
            } else if (to[0]) {
                tr_reach_pass_locked(l, (uint32_t)s, to, from_close, to_close);
            } else {
                give = take_locked(l, (uint32_t)s, from[0] ? from : l->device);
                key = tr_nearby_reach_key(from[0] ? from : l->device);
            }
        }
    } else {
        int at = stream_of(l, (uint32_t)s);
        reach_stream_t *st = at >= 0 ? &l->st[at] : NULL;
        if (st && strcmp(type, "more") == 0) {
            int64_t more = tr_jv_i64(tr_jv_get(m, "n"), 0);
            if (more > 0) st->unconfirmed -= (size_t)more < st->unconfirmed ? (size_t)more : st->unconfirmed;
        } else if (st && (strcmp(type, "ok") == 0 || strcmp(type, "shut") == 0)) {
            answered_locked(l, st, type, tr_jv_str(tr_jv_get(m, "why"), "ended"));
            pthread_cond_broadcast(&r->changed);
        }
        tr_reach_wake(l);
    }
    pthread_mutex_unlock(&r->mu);
    if (give >= 0 && !tr_nearby_accept_conn(r->n, give, key)) close(give); /* its end then reads EOF */
}

/* With `dgram` the stream is for datagrams alone and the socket returned is only closed. */
static int dial(tr_nearby_t *n, const char *through, const char *to, int64_t deadline, bool dgram) {
    struct tr_reach *r = n->reach;
    int pair[2], out = -1, error = ENOENT;
    if (!r) {
        errno = error;
        return -1;
    }
    pthread_mutex_lock(&r->mu);
    reach_link_t *l = tr_reach_link_locked(r, through && through[0] ? through : to);
    int at = l ? tr_reach_slot_locked(l) : -1;
    if (l && at < 0) error = EDQUOT;
    if (at >= 0 && socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, pair) == 0) {
        reach_stream_t *st = &l->st[at];
        uint32_t s = l->next_s;
        l->next_s += 2;
        l->refs++;
        *st = (reach_stream_t){.state = REACH_OPENING, .s = s, .fd = pair[0]};
        tr_reach_say_locked(l, "open", s, through && through[0] ? "to" : NULL, to);
        while (st->s == s && st->state == REACH_OPENING && tr_nearby_now_ms() < deadline) {
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            ts.tv_nsec += 100 * 1000000;
            ts.tv_sec += ts.tv_nsec / 1000000000;
            ts.tv_nsec %= 1000000000;
            (void)pthread_cond_timedwait(&r->changed, &r->mu, &ts);
        }
        error = ECONNREFUSED;
        if (st->s == s && st->state == REACH_OPEN && !l->dead) {
            out = pair[1];
            if (dgram) {
                snprintf(st->peer, sizeof(st->peer), "%s", to);
                tr_reach_dgram_mark_locked(st);
            }
        } else {
            if (st->s == s && st->state == REACH_DEAD) error = st->error;
            if (st->s == s) {
                if (st->state == REACH_OPENING && !l->dead) tr_reach_say_locked(l, "shut", s, "why", "ended");
                tr_reach_release_locked(st);
            }
            close(pair[1]);
        }
        tr_reach_link_unref_locked(l);
    }
    pthread_mutex_unlock(&r->mu);
    if (out < 0) errno = error;
    return out;
}

int tr_reach_dial(tr_nearby_t *n, const char *through, const char *to, int64_t deadline) {
    return dial(n, through, to, deadline, false);
}

int tr_reach_dial_given(tr_nearby_t *n, const char *to) {
    struct tr_reach *r = n->reach;
    int out = -1;
    if (!r) {
        errno = ENOENT;
        return -1;
    }
    pthread_mutex_lock(&r->mu);
    for (size_t i = 0; i < REACH_GIVEN_MAX; ++i) {
        reach_given_t *g = &r->given[i]; /* a stream over the Internet waits for this dial */
        if (!g->until_ms || g->fd < 0 || strcmp(g->peer.id, to) != 0) continue;
        out = g->fd;
        g->fd = -1;
        break;
    }
    pthread_mutex_unlock(&r->mu);
    if (out < 0) errno = ENOENT;
    return out;
}

bool tr_reach_dgram_dial(tr_nearby_t *n, const char *through, const char *to, int64_t deadline) {
    int fd = dial(n, through, to, deadline, true);
    if (fd >= 0) close(fd);
    return fd >= 0;
}
