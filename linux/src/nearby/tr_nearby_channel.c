#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <openssl/err.h>

/* An open service channel: its queue of packets and the one thread that owns its connection. */

#define BYE_MS 500    /* for the last packets, so that a dropped device is gone within a second */
#define CHECK_MS 250  /* how often the right to the channel is looked at again */
#define TURN 64       /* reads or writes before the other side gets its turn */
#define HEAD 4

typedef struct packet {
    struct packet *next;
    size_t len; /* on the wire */
    bool droppable;
    uint8_t wire[]; /* length, kind, payload */
} packet_t;

struct tr_nearby_channel {
    atomic_int refs;
    /* Fixed before anybody else sees the channel */
    const tr_nearby_service_t *service;
    char id[17];
    char device[TR_NEARBY_ID_LEN + 1];
    bool incoming;
    void *tag;
    int wake_fd;
    _Atomic int64_t moved_ms; /* when a packet other than a ping last went out or came in */

    pthread_mutex_t mu; /* guards what follows; never held while taking another lock */
    packet_t *head, *tail;
    size_t count, bytes;
    bool closing;
    char reason[16];
};

/* What the thread of one channel works with */
typedef struct {
    tr_nearby_channel_t *c;
    tr_nearby_tls_t *t;
    packet_t *out; /* being written; no longer in the queue */
    size_t sent;
    uint8_t *in;
    size_t cap, have;
    int64_t heard_ms, wrote_ms;
    const char *end; /* why it ends, when not by tr_nearby_channel_close() */
    char peer_reason[16];
} run_t;

/* ---- the object ---- */

tr_nearby_channel_t *tr_nearby_channel_ref(tr_nearby_channel_t *c) {
    atomic_fetch_add(&c->refs, 1);
    return c;
}

static void clear_queue(tr_nearby_channel_t *c) {
    while (c->head) {
        packet_t *p = c->head;
        c->head = p->next;
        free(p);
    }
    c->tail = NULL;
    c->count = c->bytes = 0;
}

void tr_nearby_channel_unref(tr_nearby_channel_t *c) {
    if (!c || atomic_fetch_sub(&c->refs, 1) != 1) return;
    clear_queue(c);
    pthread_mutex_destroy(&c->mu);
    close(c->wake_fd);
    free(c);
}

const char *tr_nearby_channel_id(const tr_nearby_channel_t *c) { return c->id; }
const char *tr_nearby_channel_device(const tr_nearby_channel_t *c) { return c->device; }
bool tr_nearby_channel_incoming(const tr_nearby_channel_t *c) { return c->incoming; }
void *tr_nearby_channel_tag(const tr_nearby_channel_t *c) { return c->tag; }
int tr_nearby_channel_wake_fd(const tr_nearby_channel_t *c) { return c->wake_fd; }

void tr_nearby_channel_reason(tr_nearby_channel_t *c, char out[16]) {
    pthread_mutex_lock(&c->mu);
    memcpy(out, c->reason, sizeof(c->reason));
    pthread_mutex_unlock(&c->mu);
}

/* ---- the registry ---- */

tr_nearby_channel_t *tr_nearby_channel_new(tr_nearby_t *n, const tr_nearby_service_t *service,
                                           const char *device, bool incoming, void *tag) {
    tr_nearby_channel_t *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    atomic_init(&c->refs, 1);
    c->service = service;
    c->incoming = incoming;
    c->tag = tag;
    snprintf(c->device, sizeof(c->device), "%s", device);
    c->wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (c->wake_fd < 0 || !tr_nearby_random_id(c->id)) {
        if (c->wake_fd >= 0) close(c->wake_fd);
        free(c);
        return NULL;
    }
    pthread_mutex_init(&c->mu, NULL);

    size_t same = 0;
    tr_nearby_channel_t **slot = NULL;
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (!n->channels[i]) slot = &n->channels[i];
        else same += strcmp(n->channels[i]->device, device) == 0;
    }
    if (same >= TR_NEARBY_CHANNELS_PER_DEVICE) slot = NULL;
    if (slot) *slot = c;
    pthread_mutex_unlock(&n->mu);
    if (!slot) {
        tr_nearby_channel_unref(c);
        return NULL;
    }
    return c;
}

void tr_nearby_channel_discard(tr_nearby_t *n, tr_nearby_channel_t *c) {
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        if (n->channels[i] == c) n->channels[i] = NULL;
    }
    pthread_mutex_unlock(&n->mu);
    pthread_mutex_lock(&c->mu);
    c->closing = true; /* for those who kept it */
    clear_queue(c);
    pthread_mutex_unlock(&c->mu);
    tr_nearby_channel_unref(c);
}

/* ---- sending ---- */

static packet_t *packet(uint8_t kind, const void *data, size_t len, bool droppable) {
    packet_t *p = malloc(sizeof(*p) + HEAD + 1 + len);
    if (!p) return NULL;
    *p = (packet_t){.len = HEAD + 1 + len, .droppable = droppable};
    uint32_t n = (uint32_t)(len + 1);
    for (int i = 0; i < HEAD; ++i) p->wire[i] = (uint8_t)(n >> (24 - 8 * i));
    p->wire[HEAD] = kind;
    if (len) memcpy(p->wire + HEAD + 1, data, len);
    return p;
}

static void append_locked(tr_nearby_channel_t *c, packet_t *p) {
    if (c->tail) c->tail->next = p;
    else c->head = p;
    c->tail = p;
    c->count++;
    c->bytes += p->len;
}

static bool full_locked(const tr_nearby_channel_t *c, size_t len) {
    return c->count >= TR_NEARBY_QUEUE_PACKETS || c->bytes + len > TR_NEARBY_QUEUE_BYTES;
}

static bool drop_oldest_locked(tr_nearby_channel_t *c) {
    for (packet_t *p = c->head, *before = NULL; p; before = p, p = p->next) {
        if (!p->droppable) continue;
        if (before) before->next = p->next;
        else c->head = p->next;
        if (c->tail == p) c->tail = before;
        c->count--;
        c->bytes -= p->len;
        free(p);
        return true;
    }
    return false;
}

static bool crowded_locked(const tr_nearby_channel_t *c) {
    size_t waiting = 0;
    for (const packet_t *p = c->head; p; p = p->next) waiting += p->droppable;
    return waiting >= TR_NEARBY_QUEUE_DROPPABLE;
}

static bool close_locked(tr_nearby_channel_t *c, const char *reason) {
    if (c->closing) return false;
    c->closing = true;
    snprintf(c->reason, sizeof(c->reason), "%s", reason);
    (void)eventfd_write(c->wake_fd, 1);
    return true;
}

static bool reason_ok(const char *s) {
    size_t len = s ? strnlen(s, 16) : 0;
    return len > 0 && len < 16 && strspn(s, "abcdefghijklmnopqrstuvwxyz") == len;
}

void tr_nearby_channel_close(tr_nearby_channel_t *c, const char *reason) {
    pthread_mutex_lock(&c->mu);
    (void)close_locked(c, reason_ok(reason) ? reason : "ended");
    pthread_mutex_unlock(&c->mu);
}

bool tr_nearby_channel_send(tr_nearby_channel_t *c, uint8_t kind, const void *data, size_t len, bool droppable) {
    if (kind == TR_NEARBY_PACKET_PING || len >= TR_NEARBY_PACKET_MAX || (len && !data) ||
        (kind == TR_NEARBY_PACKET_JSON && len > TR_NEARBY_JSON_MAX)) {
        return false;
    }
    packet_t *p = packet(kind, data, len, droppable);
    if (!p) return false;
    pthread_mutex_lock(&c->mu);
    if (!c->closing && droppable && crowded_locked(c)) (void)drop_oldest_locked(c);
    while (!c->closing && full_locked(c, p->len) && drop_oldest_locked(c)) {}
    bool ok = !c->closing && !full_locked(c, p->len);
    if (ok) {
        append_locked(c, p);
        atomic_store(&c->moved_ms, tr_nearby_now_ms());
        (void)eventfd_write(c->wake_fd, 1);
    } else if (!droppable) {
        (void)close_locked(c, "slow");
    }
    pthread_mutex_unlock(&c->mu);
    if (!ok) free(p);
    return ok;
}

size_t tr_nearby_channel_backlog(tr_nearby_channel_t *c) {
    pthread_mutex_lock(&c->mu);
    size_t bytes = c->bytes;
    pthread_mutex_unlock(&c->mu);
    return bytes;
}

bool tr_nearby_channel_json(tr_nearby_channel_t *c, tr_jb_t *jb) {
    size_t len = 0;
    char *json = tr_jb_take(jb, &len);
    bool ok = json && tr_nearby_channel_send(c, TR_NEARBY_PACKET_JSON, json, len, false);
    free(json);
    return ok;
}

/* ---- the thread ---- */


static bool closing(tr_nearby_channel_t *c) {
    pthread_mutex_lock(&c->mu);
    bool yes = c->closing;
    pthread_mutex_unlock(&c->mu);
    return yes;
}

/* One complete packet. A JSON one must be an object with "t"; "bye" ends the channel here. */
static void take_packet(run_t *r) {
    uint8_t kind = r->in[HEAD];
    const uint8_t *data = r->in + HEAD + 1;
    size_t len = r->have - HEAD - 1;
    if (kind == TR_NEARBY_PACKET_PING) return;
    atomic_store(&r->c->moved_ms, tr_nearby_now_ms());
    if (kind == TR_NEARBY_PACKET_JSON) {
        if (len > TR_NEARBY_JSON_MAX) {
            r->end = "invalid";
            return;
        }
        tr_jv_t *root = tr_json_parse((const char *)data, len);
        const tr_jv_t *t = tr_jv_get(root, "t");
        bool deliver = tr_jv_is_str(t);
        if (deliver && strcmp(t->u.str.s, "bye") == 0) {
            const char *why = tr_jv_str(tr_jv_get(root, "reason"), "");
            snprintf(r->peer_reason, sizeof(r->peer_reason), "%s", reason_ok(why) ? why : "ended");
            r->end = r->peer_reason;
            deliver = false;
        }
        tr_json_free(root);
        if (!deliver) return;
    }
    r->c->service->on_packet(r->c->service->user, r->c, kind, data, len);
}

/* True when more may be waiting. */
static bool take_in(run_t *r) {
    for (int turn = 0; turn < TURN && !r->end && !closing(r->c); ++turn) {
        size_t total = HEAD;
        if (r->have >= HEAD) {
            uint32_t n = (uint32_t)r->in[0] << 24 | (uint32_t)r->in[1] << 16 | (uint32_t)r->in[2] << 8 | r->in[3];
            if (n == 0 || n > TR_NEARBY_PACKET_MAX) {
                r->end = "invalid";
                return false;
            }
            total += n;
        }
        if (total > r->cap) {
            uint8_t *grown = realloc(r->in, total);
            if (!grown) {
                r->end = "connection";
                return false;
            }
            r->in = grown;
            r->cap = total;
        }
        size_t got = 0;
        tr_nearby_io_t io = tr_nearby_tls_read(r->t, r->in + r->have, total - r->have, &got, 0);
        if (io == TR_NEARBY_IO_TIMEOUT) return false;
        if (io != TR_NEARBY_IO_OK) {
            /* tr_nearby_stop(): "ended", unless closed here before. */
            r->end = io == TR_NEARBY_IO_STOPPED ? "ended" : "connection";
            if (io != TR_NEARBY_IO_STOPPED) r->t->broken = true;
            return false;
        }
        r->have += got;
        if (r->have > HEAD && r->have == total && total > HEAD) {
            r->heard_ms = tr_nearby_now_ms();
            take_packet(r);
            r->have = 0;
        }
    }
    return true;
}

/* Writes what it can without waiting. Sets `events` to what it waits for; true when it could go
 * on at once. */
static bool put_out(run_t *r, short *events) {
    for (int turn = 0; turn < TURN; ++turn) {
        if (!r->out) {
            pthread_mutex_lock(&r->c->mu);
            r->out = r->c->head;
            if (r->out) {
                r->c->head = r->out->next;
                if (!r->c->head) r->c->tail = NULL;
                r->c->count--;
                r->c->bytes -= r->out->len;
            }
            pthread_mutex_unlock(&r->c->mu);
            r->sent = 0;
            r->wrote_ms = tr_nearby_now_ms();
            if (!r->out) return false;
        }
        ERR_clear_error();
        size_t n = 0;
        int rc = SSL_write_ex(r->t->ssl, r->out->wire + r->sent, r->out->len - r->sent, &n);
        if (rc != 1) {
            int err = SSL_get_error(r->t->ssl, rc);
            if (err == SSL_ERROR_WANT_WRITE) {
                *events |= POLLOUT;
            } else if (err != SSL_ERROR_WANT_READ) {
                r->t->broken = true;
                r->end = "connection";
            }
            return false;
        }
        r->sent += n;
        r->wrote_ms = tr_nearby_now_ms();
        if (r->sent == r->out->len) {
            free(r->out);
            r->out = NULL;
        }
    }
    return true;
}

/* NULL while the channel may stay. Unpairing, removing and hiding take back what was given. */
static const char *revoked(tr_nearby_t *n, const tr_nearby_channel_t *c, tr_nearby_relation_t as, bool removed) {
    bool trusted = tr_nearby_trusts(n, c->device);
    if (as == TR_NEARBY_OWN && !trusted) return "unpaired";
    if (as == TR_NEARBY_FRIEND && !trusted && !tr_nearby_is_friend(n, c->device)) return "unpaired";
    if (!removed && n->trust && tr_nearby_trust_removed(n->trust, c->device)) return "unpaired";
    if (c->incoming && !tr_nearby_welcomes(n, c->device)) return "hidden";
    return NULL;
}

static void pump(tr_nearby_t *n, run_t *r, tr_nearby_relation_t as, bool removed) {
    tr_nearby_channel_t *c = r->c;
    int64_t silence = n->idle_ms, now = tr_nearby_now_ms(), ping = now + silence / 3, check = now;
    r->heard_ms = r->wrote_ms = now;
    atomic_store(&c->moved_ms, now);
    while (!r->end && !closing(c)) {
        now = tr_nearby_now_ms();
        if (now >= check) {
            const char *why = revoked(n, c, as, removed);
            int after = c->service->quiet_ms;
            if (!why && after > 0 && now - atomic_load(&c->moved_ms) >= after) why = "quiet";
            if (why) {
                tr_nearby_channel_close(c, why);
                break;
            }
            check = now + CHECK_MS;
        }
        if (now - r->heard_ms >= silence || (r->out && now - r->wrote_ms >= silence)) {
            r->end = "connection";
            break;
        }
        if (now >= ping) {
            packet_t *p = packet(TR_NEARBY_PACKET_PING, NULL, 0, false);
            pthread_mutex_lock(&c->mu);
            if (p && !full_locked(c, p->len)) append_locked(c, p);
            else free(p); /* a full queue says enough */
            pthread_mutex_unlock(&c->mu);
            ping = now + silence / 3;
        }
        short events = POLLIN;
        bool more = put_out(r, &events);
        if (r->end) break;
        more = take_in(r) || more;
        if (r->end) break;

        int64_t until = ping < check ? ping : check;
        if (r->heard_ms + silence < until) until = r->heard_ms + silence;
        int64_t left = more || until < now ? 0 : until - now;
        struct pollfd p[3] = {{.fd = r->t->stop_fd[0], .events = POLLIN},
                              {.fd = c->wake_fd, .events = POLLIN},
                              {.fd = r->t->fd, .events = events}};
        if (poll(p, 3, (int)left) < 0 && errno != EINTR) r->end = "connection";
        if (p[0].revents) r->end = "ended";
        if (p[1].revents) {
            eventfd_t drained;
            (void)eventfd_read(c->wake_fd, &drained); /* before the queue is looked at */
        }
    }
}

/* Sends what is left and then "bye". A peer that takes nothing gets BYE_MS. */
static void say_bye(run_t *r, const char *why) {
    tr_nearby_channel_t *c = r->c;
    char json[64];
    int len = snprintf(json, sizeof(json), "{\"t\":\"bye\",\"reason\":\"%s\"}", why);
    packet_t *bye = packet(TR_NEARBY_PACKET_JSON, json, (size_t)len, false);
    pthread_mutex_lock(&c->mu);
    /* Nothing more goes to a device that lost the right to it, or that does not keep up. */
    if (strcmp(why, "unpaired") == 0 || strcmp(why, "hidden") == 0 || strcmp(why, "slow") == 0 ||
        strcmp(why, "invalid") == 0) {
        clear_queue(c);
    }
    if (bye) append_locked(c, bye);
    pthread_mutex_unlock(&c->mu);

    r->t->stop_fd[0] = r->t->stop_fd[1] = -1; /* or nothing could be said while stopping */
    int64_t deadline = tr_nearby_now_ms() + BYE_MS;
    for (;;) {
        short events = POLLIN;
        bool more = put_out(r, &events);
        if (r->t->broken) break;
        pthread_mutex_lock(&c->mu);
        bool done = !r->out && !c->head;
        pthread_mutex_unlock(&c->mu);
        int64_t left = deadline - tr_nearby_now_ms();
        if (done || left <= 0) break;
        /* What still comes is discarded, so that a peer that also writes can go on. */
        char sink[4096];
        size_t got = 0;
        tr_nearby_io_t io = tr_nearby_tls_read(r->t, sink, sizeof(sink), &got, 0);
        if (io == TR_NEARBY_IO_OK) continue;
        if (io != TR_NEARBY_IO_TIMEOUT) break;
        if (!more) (void)tr_nearby_tls_wait(r->t, events, -1, deadline);
    }
    if (r->out) r->t->broken = true; /* cut within a packet: nothing may follow */
}

void tr_nearby_channel_run(tr_nearby_t *n, tr_nearby_channel_t *c, tr_nearby_tls_t *t,
                           const tr_nearby_accepted_t *accepted) {
    run_t r = {.c = c, .t = t};
    t->stop_fd[1] = -1; /* from here the wake descriptor is read */
    c->service->on_open(c->service->user, c, &accepted->ask, accepted->answer_args);
    pump(n, &r, accepted->ask.relation, accepted->removed);

    pthread_mutex_lock(&c->mu);
    if (!c->closing) { /* ended by the peer, the connection or the end of everything */
        c->closing = true;
        snprintf(c->reason, sizeof(c->reason), "%s", r.end ? r.end : "ended");
    }
    char why[16];
    memcpy(why, c->reason, sizeof(why));
    pthread_mutex_unlock(&c->mu);
    if (!t->broken && r.end != r.peer_reason) say_bye(&r, why);
    if (r.out) t->broken = true;
    free(r.out);
    free(r.in);
    c->service->on_close(c->service->user, c, why);
    tr_nearby_tls_close(t, true);
    tr_nearby_channel_discard(n, c);
}

void tr_nearby_channel_drop_device(tr_nearby_t *n, const char *id) {
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX; ++i) {
        tr_nearby_channel_t *c = n->channels[i];
        if (c && strcmp(c->device, id) == 0) tr_nearby_channel_close(c, "unpaired");
    }
    for (size_t i = 0; i < TR_NEARBY_PROMPTS_MAX; ++i) {
        tr_nearby_waiting_t *w = &n->prompts[i];
        if (!w->used || strcmp(w->pub.peer_id, id) != 0) continue;
        w->dropped = true;
        (void)eventfd_write(w->answer_fd, 1);
    }
    pthread_mutex_unlock(&n->mu);
}
