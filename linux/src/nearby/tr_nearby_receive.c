#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include "transfer/tr_transfer_internal.h"

#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/statvfs.h>
#include <unistd.h>

/* Of the eight connections, so that one device leaves room for others. It gets no more by
 * pushing others out. */
#define CONNS_PER_ADDRESS 3
/* A sender that brings less than this within the idle limit counts as idle. */
#define PROGRESS_MIN 1024
#define REOPEN_MS 5000
#define HELLO_MS 10000 /* from the handshake to the last byte of the answer */
#define SPARE_SPACE (UINT64_C(64) << 20)

typedef struct {
    tr_nearby_state_t state;
    const char *reason;
} outcome_t;

/* ---- asking ---- */

/* NULL when `total` fits in the Downloads folder with room to spare. */
static const char *space_problem(uint64_t total) {
    char dir[PATH_MAX];
    struct statvfs fs;
    tr_transfer_resolve_user_dir("XDG_DOWNLOAD_DIR", "Downloads", dir, sizeof(dir));
    if (statvfs(dir, &fs) != 0) return "storage";
    uint64_t available;
    if (__builtin_mul_overflow((uint64_t)fs.f_bavail, (uint64_t)fs.f_frsize, &available)) {
        available = UINT64_MAX;
    }
    return available > total + SPARE_SPACE ? NULL : "space";
}

static int take_answer(tr_nearby_t *n, tr_nearby_entry_t *e) {
    pthread_mutex_lock(&n->mu);
    int answer = e->answer;
    if (answer == TR_NEARBY_ANSWER_NONE) e->answer = TR_NEARBY_ANSWER_LATE;
    pthread_mutex_unlock(&n->mu);
    return answer;
}

/* ACTIVE when accepted. The sender must stay silent, so any byte ends the request. */
static outcome_t wait_for_answer(tr_nearby_t *n, tr_nearby_entry_t *e, tr_nearby_tls_t *t) {
    int64_t deadline = tr_nearby_now_ms() + n->answer_timeout_ms;
    for (;;) {
        tr_nearby_io_t io = tr_nearby_tls_peek(t);
        if (io == TR_NEARBY_IO_OK) return (outcome_t){TR_NEARBY_FAILED, "invalid"};
        if (io != TR_NEARBY_IO_TIMEOUT) return (outcome_t){TR_NEARBY_CANCELLED, NULL};
        io = tr_nearby_tls_wait(t, POLLIN, e->answer_fd, deadline);
        if (io == TR_NEARBY_IO_OK) continue;
        if (io == TR_NEARBY_IO_STOPPED) return (outcome_t){TR_NEARBY_CANCELLED, NULL};
        switch (take_answer(n, e)) { /* one given at the last moment still counts */
        case TR_NEARBY_ANSWER_YES:
            return (outcome_t){TR_NEARBY_ACTIVE, NULL};
        case TR_NEARBY_ANSWER_NO:
            return (outcome_t){TR_NEARBY_REFUSED, "declined"};
        default:
            return (outcome_t){TR_NEARBY_REFUSED, "timeout"};
        }
    }
}

/* ---- saving ---- */

static outcome_t broken_off(tr_nearby_io_t io) {
    if (io == TR_NEARBY_IO_STOPPED) return (outcome_t){TR_NEARBY_CANCELLED, NULL};
    bool closed = io == TR_NEARBY_IO_CLOSED || io == TR_NEARBY_IO_CUT;
    return (outcome_t){TR_NEARBY_FAILED, closed ? "size" : "connection"};
}

static const char *write_file(int fd, const char *buf, size_t len) {
    while (len > 0) {
        ssize_t w = write(fd, buf, len);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return (w < 0 && (errno == ENOSPC || errno == EDQUOT)) ? "space" : "storage";
        buf += w;
        len -= (size_t)w;
    }
    return NULL;
}

/* tr_transfer decodes percent signs, which here are ordinary characters. */
static void escape_percent(const char *name, char out[256 * 3]) {
    size_t o = 0;
    for (; *name; ++name) {
        out[o++] = *name;
        if (*name == '%') {
            out[o++] = '2';
            out[o++] = '5';
        }
    }
    out[o] = '\0';
}

/* How a transfer moves on. Across files, or many small ones would seem slow. */
typedef struct {
    uint64_t done;
    uint64_t mark;    /* `done` when the time was last extended */
    int64_t deadline;
} pace_t;

/* DONE when the file is saved under its final name; otherwise nothing is left of it. */
static outcome_t save_file(tr_nearby_t *n, tr_nearby_entry_t *e, tr_nearby_tls_t *t,
                           const tr_nearby_file_t *file, bool last, char *buf, pace_t *pace) {
    char name[256 * 3];
    escape_percent(file->name, name);
    tr_upload_handle_t h;
    int status = 0;
    char err[128];
    if (tr_transfer_begin_upload(n->transfer, name, "downloads", NULL, NULL, NULL, false, &h,
                                 &status, err, sizeof(err)) != 0) {
        return (outcome_t){TR_NEARBY_FAILED, "storage"};
    }
    outcome_t out = {TR_NEARBY_DONE, NULL};
    for (uint64_t left = file->size; left > 0 && out.state == TR_NEARBY_DONE;) {
        size_t got = 0;
        tr_nearby_io_t io = tr_nearby_tls_read(
            t, buf, left < TR_NEARBY_CHUNK ? (size_t)left : TR_NEARBY_CHUNK, &got,
            pace->deadline);
        if (io != TR_NEARBY_IO_OK) {
            out = broken_off(io);
            break;
        }
        int64_t before = tr_nearby_now_ms();
        const char *problem = write_file(h.fd, buf, got);
        if (problem) out = (outcome_t){TR_NEARBY_FAILED, problem};
        left -= got;
        pace->done += got;
        if (pace->done - pace->mark >= PROGRESS_MIN) {
            pace->mark = pace->done;
            pace->deadline = tr_nearby_now_ms() + n->idle_ms;
        } else {
            pace->deadline += tr_nearby_now_ms() - before; /* a slow disk is not the sender's fault */
        }
        tr_nearby_transfer_progress(n, e, pace->done);
    }
    if (out.state == TR_NEARBY_DONE && last && tr_nearby_tls_peek(t) == TR_NEARBY_IO_OK) {
        out = (outcome_t){TR_NEARBY_FAILED, "size"};
    }
    if (out.state != TR_NEARBY_DONE) {
        tr_transfer_abort_upload(n->transfer, &h);
    } else if (tr_transfer_finish_upload(n->transfer, &h) != 0) {
        out = (outcome_t){TR_NEARBY_FAILED, "storage"};
    }
    return out;
}

static outcome_t save_all(tr_nearby_t *n, tr_nearby_entry_t *e, tr_nearby_tls_t *t,
                          const tr_nearby_offer_t *offer) {
    tr_nearby_io_t io = tr_nearby_frame_write(t, tr_nearby_reply_build("accept", NULL, 0),
                                              TR_NEARBY_IDLE_MS);
    if (io != TR_NEARBY_IO_OK) return broken_off(io);
    char *buf = malloc(TR_NEARBY_CHUNK);
    if (!buf) return (outcome_t){TR_NEARBY_FAILED, "storage"};
    outcome_t out = {TR_NEARBY_DONE, NULL};
    pace_t pace = {.deadline = tr_nearby_now_ms() + n->idle_ms};
    for (size_t i = 0; i < offer->count && out.state == TR_NEARBY_DONE; ++i) {
        out = save_file(n, e, t, &offer->files[i], i + 1 == offer->count, buf, &pace);
    }
    free(buf);
    return out;
}

/* ---- connections ---- */

static void release_conn(tr_nearby_t *n, tr_nearby_conn_t *c) {
    pthread_mutex_lock(&n->mu);
    c->used = false;
    pthread_mutex_unlock(&n->mu);
}

/* From now on this connection keeps its place. False when another one has it already. */
static bool keep_place(tr_nearby_t *n, tr_nearby_conn_t *c) {
    pthread_mutex_lock(&n->mu);
    c->settled = true;
    bool ok = !c->leaving;
    pthread_mutex_unlock(&n->mu);
    return ok;
}

/* Runs an offer that passed every check, up to the last message. `direct`: without asking. */
static void run_request(tr_nearby_t *n, tr_nearby_conn_t *c, tr_nearby_tls_t *t,
                        tr_nearby_entry_t *e, const tr_nearby_offer_t *offer, bool direct) {
    outcome_t out = {TR_NEARBY_ACTIVE, NULL};
    if (!direct) {
        tr_nearby_transfer_announce(n, e);
        out = wait_for_answer(n, e, t);
    }
    /* A withdrawn request counts too, or repeating it would never be stopped. */
    bool strike = out.state != TR_NEARBY_ACTIVE;
    if (strike) {
        pthread_mutex_lock(&n->mu);
        tr_nearby_guard_strike(&n->guard, c->addr, tr_nearby_now_ms());
        pthread_mutex_unlock(&n->mu);
    } else {
        tr_nearby_transfer_activate(n, e);
        out = save_all(n, e, t, offer);
    }
    tr_nearby_transfer_finish(n, e, t, out.state, out.reason);

    char *reply = NULL;
    if (out.state == TR_NEARBY_DONE) {
        reply = tr_nearby_reply_build("done", NULL, (int64_t)offer->count);
    } else if (out.reason) { /* none was accepted yet when `strike` is set */
        reply = tr_nearby_reply_build(strike ? "refuse" : "error", out.reason, 0);
    }
    /* No reply when cancelled or lost: closing says it all. */
    if (reply) (void)tr_nearby_frame_write(t, reply, TR_NEARBY_HANDSHAKE_MS);
    tr_nearby_tls_close(t, true);
}

static void refuse(tr_nearby_tls_t *t, const char *reason, int idle_ms) {
    (void)tr_nearby_frame_write(t, tr_nearby_reply_build("refuse", reason, 0), idle_ms);
    tr_nearby_tls_close(t, true);
}

/* A device told where it can be reached. Exchange verified tailnet or LAN routes. */
static void introduced(tr_nearby_t *n, const char *id, const tr_nearby_conn_t *c, const tr_nearby_hello_t *hello) {
    uint32_t local;
    if (tr_nearby_through_tailnet(n, c->fd, c->addr, &local)) {
        tr_nearby_heard(n, id, hello, c->addr, hello->port, local, false);
    } else if (!tr_nearby_key_is_bluetooth(c->addr)) {
        tr_nearby_heard_lan(n, id, hello, c->addr, hello->port);
    }
}

/* Somebody asks who we are. Nothing is shown and nothing counts against them. `refusal`:
 * a reason that applies to any message. */
static void answer_hello(tr_nearby_t *n, const tr_nearby_conn_t *c, tr_nearby_tls_t *t, const char *peer_id,
                         const char *json, size_t len, const char *refusal, int64_t deadline) {
    tr_nearby_hello_t asker, own = {.device = "desktop"};
    if (!refusal && !tr_nearby_hello_parse(json, len, false, &asker)) refusal = "invalid";
    int64_t left = deadline - tr_nearby_now_ms();
    if (left <= 0) return;
    if (refusal) {
        refuse(t, refusal, (int)left);
        return;
    }
    memcpy(own.name, n->name, sizeof(own.name));
    tr_nearby_own_user(n, own.user);
    if (asker.port != 0) tr_nearby_mesh_fill_hello(n, peer_id, &own);
    tr_nearby_io_t io = tr_nearby_frame_write(t, tr_nearby_hello_build(&own, true), (int)left);
    if (io == TR_NEARBY_IO_OK && asker.port != 0) {
        introduced(n, peer_id, c, &asker);
        tr_nearby_mesh_ingest(n, c->addr, asker.port, &asker);
    }
    tr_nearby_tls_close(t, true);
}

/* A channel stays open for long, so it does not count against the connections. */
static void serve_channel(tr_nearby_t *n, tr_nearby_conn_t *c, tr_nearby_tls_t *t, const char *peer_id,
                          char *json, size_t len, const char *refusal, bool *released) {
    tr_nearby_accepted_t a;
    tr_nearby_channel_t *channel = tr_nearby_service_asked(n, t, peer_id, c->addr, json, len, refusal, &a);
    free(json);
    if (!channel) return;
    release_conn(n, c); /* `c` may be another connection from here on */
    *released = true;
    tr_nearby_channel_run(n, channel, t, &a);
    tr_nearby_accepted_free(&a);
}

/* `released`: set once `c` no longer belongs to this thread. */
static void handle(tr_nearby_t *n, tr_nearby_conn_t *c, tr_nearby_tls_t *t, bool *released) {
    int64_t hello_deadline = tr_nearby_now_ms() + HELLO_MS;
    if (tr_nearby_tls_handshake(t, n->ctx, true, tr_nearby_now_ms() + TR_NEARBY_HANDSHAKE_MS) !=
        TR_NEARBY_IO_OK) {
        return;
    }
    tr_nearby_transfer_t init = {.incoming = true, .via_bluetooth = tr_nearby_key_is_bluetooth(c->addr),
                                 .via_tailnet = !tr_nearby_key_is_bluetooth(c->addr) && tr_nearby_in_tailnet_range(c->addr)};
    if (!tr_nearby_tls_peer_id(t, init.peer_id)) return;
    if (tr_nearby_trusts(n, init.peer_id) && !keep_place(n, c)) return;
    char *json = NULL;
    size_t len = 0;
    tr_nearby_io_t io = tr_nearby_frame_read(t, &json, &len, tr_nearby_now_ms() + TR_NEARBY_OFFER_MS);
    if (io != TR_NEARBY_IO_OK && io != TR_NEARBY_IO_BAD) return;
    if (!keep_place(n, c)) {
        free(json);
        return;
    }

    bool trusted = tr_nearby_trusts(n, init.peer_id);
    bool hidden = !tr_nearby_welcomes(n, init.peer_id);
    pthread_mutex_lock(&n->mu);
    bool blocked = !trusted && tr_nearby_guard_blocked(&n->guard, c->addr, tr_nearby_now_ms());
    pthread_mutex_unlock(&n->mu);

    tr_nearby_message_t type = tr_nearby_message_type(json, len);
    /* A friend may ask when only paired devices may, but it may not try passkeys. */
    if (type == TR_NEARBY_MESSAGE_PAIR && !trusted && n->trust && tr_nearby_trust_who(n->trust) == TR_NEARBY_WHO_PAIRED) {
        hidden = true;
    }
    const char *refusal = hidden ? "hidden" : blocked ? "limit" : NULL;
    if (type == TR_NEARBY_MESSAGE_UNPAIR && n->trust) {
        tr_nearby_unpaired_by(n, t, init.peer_id, tr_nearby_unpair_left(json, len), refusal);
        free(json);
        return;
    }
    if (type == TR_NEARBY_MESSAGE_CONNECT) {
        tr_nearby_access_asked(n, t, init.peer_id, c->addr, json, len, refusal);
        free(json);
        return;
    }
    if (type == TR_NEARBY_MESSAGE_HELLO || (type == TR_NEARBY_MESSAGE_PAIR && n->trust)) {
        if (type == TR_NEARBY_MESSAGE_HELLO) {
            answer_hello(n, c, t, init.peer_id, json, len, refusal, hello_deadline);
        } else {
            tr_nearby_pair_asked(n, t, init.peer_id, c->addr, json, len, refusal);
        }
        free(json);
        return;
    }

    if (type == TR_NEARBY_MESSAGE_SERVICE) {
        serve_channel(n, c, t, init.peer_id, json, len, refusal, released);
        return;
    }

    tr_nearby_offer_t offer = {0};
    tr_nearby_entry_t *e = NULL;
    if (refusal) {
        /* nothing else matters */
    } else if (!json || !tr_nearby_offer_parse(json, len, &offer)) {
        refusal = "invalid";
    } else if (!trusted && tr_nearby_request_busy(n, init.peer_id, c->addr)) {
        refusal = "busy";
    } else if (init.via_bluetooth && offer.total > TR_NEARBY_BT_FILES_MAX) {
        refusal = "slow";
    } else if (!(refusal = space_problem(offer.total))) {
        snprintf(init.peer_name, sizeof(init.peer_name), "%s", offer.name);
        snprintf(init.peer_type, sizeof(init.peer_type), "%s", offer.device);
        memcpy(init.user, offer.user, sizeof(init.user));
        snprintf(init.file, sizeof(init.file), "%s", offer.files[0].name);
        init.count = offer.count;
        init.total = offer.total;
        if (trusted) init.state = TR_NEARBY_ACTIVE; /* nobody is asked */
        e = tr_nearby_transfer_add(n, &init, c->addr); /* checks again: others ran meanwhile */
        if (!e) refusal = "busy";
    }
    free(json);
    if (e) {
        t->stop_fd[1] = e->stop_fd;
        run_request(n, c, t, e, &offer, trusted);
    } else {
        refuse(t, refusal, TR_NEARBY_HANDSHAKE_MS);
    }
    tr_nearby_offer_free(&offer);
}

static void *conn_main(void *arg) {
    tr_nearby_conn_t *c = arg;
    tr_nearby_t *n = c->owner;
    tr_nearby_tls_t t = {.fd = c->fd, .stop_fd = {n->stop_fd, -1}};
    bool released = false;
    handle(n, c, &t, &released);
    if (!released) (void)keep_place(n, c); /* or claim_conn() could shut down a descriptor that is another one by then */
    tr_nearby_tls_close(&t, false);
    if (!released) release_conn(n, c);
    tr_nearby_worker_done(n);
    return NULL;
}

/* NULL when too many connections are taken by this address, or all by such that keep their place.
 * Otherwise the oldest one that has not said anything yet gives way: silence must not keep
 * others out. */
static tr_nearby_conn_t *claim_conn(tr_nearby_t *n, int fd, uint32_t addr) {
    tr_nearby_conn_t *slot = NULL, *oldest = NULL;
    int same = 0, taken = 0;
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < TR_NEARBY_CONN_SLOTS; ++i) {
        tr_nearby_conn_t *c = &n->conns[i];
        if (!c->used) {
            slot = c;
        } else if (!c->leaving) {
            taken++;
            same += c->addr == addr;
            if (!c->settled && (!oldest || c->seq < oldest->seq)) oldest = c;
        }
    }
    bool full = taken >= TR_NEARBY_CONNS_MAX;
    if (same >= CONNS_PER_ADDRESS || (full && !oldest)) slot = NULL;
    if (slot && full) {
        oldest->leaving = true;
        (void)shutdown(oldest->fd, SHUT_RDWR); /* wakes its thread, which closes it */
    }
    if (slot) *slot = (tr_nearby_conn_t){.owner = n, .used = true, .fd = fd, .addr = addr, .seq = ++n->next_conn};
    pthread_mutex_unlock(&n->mu);
    return slot;
}

/* Read each time: networks come and go. */
static bool may_connect(tr_nearby_t *n, uint32_t addr, int fd) {
    if (tr_nearby_in_tailnet_range(addr)) return tr_nearby_arrived_tailnet(n, addr, fd);
    tr_nearby_net_t nets[TR_NEARBY_NETS_MAX];
    return tr_nearby_ip_allowed(addr) &&
           tr_nearby_peer_allowed(addr, nets, tr_nearby_own_nets(nets, TR_NEARBY_NETS_MAX));
}

static void set_port(tr_nearby_t *n, uint16_t port) {
    pthread_mutex_lock(&n->mu);
    n->port = port;
    pthread_mutex_unlock(&n->mu);
}

bool tr_nearby_listen(tr_nearby_t *n) {
    uint16_t port = 0;
    n->listen_fd = tr_nearby_open_listener(n->wanted_port, &port);
    if (n->listen_fd < 0) n->listen_fd = tr_nearby_open_listener(0, &port);
    if (n->listen_fd >= 0) set_port(n, port);
    return n->listen_fd >= 0;
}

/* Hidden, the port is closed: an open one would tell that this computer is here.
 * False when it should be open and cannot be. */
static bool follow_visibility(tr_nearby_t *n) {
    bool visible = tr_nearby_visible(n);
    if (visible == (n->listen_fd >= 0)) return true;
    if (visible) {
        if (!tr_nearby_listen(n)) return false;
    } else {
        close(n->listen_fd);
        n->listen_fd = -1;
        set_port(n, 0);
    }
    (void)eventfd_write(n->wake_fd, 1);
    return true;
}

void *tr_nearby_listen_main(void *arg) {
    tr_nearby_t *n = arg;
    for (;;) {
        bool ok = follow_visibility(n);
        struct pollfd p[3] = {{.fd = n->stop_fd, .events = POLLIN},
                              {.fd = n->listen_wake_fd, .events = POLLIN},
                              {.fd = n->listen_fd, .events = POLLIN}}; /* -1 is skipped */
        (void)poll(p, 3, ok ? -1 : REOPEN_MS);
        if (p[0].revents) break;
        if (p[1].revents) {
            eventfd_t drained;
            (void)eventfd_read(n->listen_wake_fd, &drained);
            continue;
        }
        if (!p[2].revents) continue;
        struct sockaddr_in peer = {0};
        socklen_t len = sizeof(peer);
        int fd = accept4(n->listen_fd, (struct sockaddr *)&peer, &len, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (fd < 0) {
            /* Out of descriptors: the connection stays queued, so do not spin. */
            if (errno != EAGAIN && errno != EINTR && errno != ECONNABORTED) (void)poll(p, 1, 200);
            continue;
        }
        uint32_t from = peer.sin_addr.s_addr; /* no socket peer may pass for a stream of `reach` */
        if (tr_nearby_key_is_reach(from) || !tr_nearby_accept_conn(n, fd, from)) close(fd);
    }
    tr_nearby_worker_done(n);
    return NULL;
}

bool tr_nearby_accept_conn(tr_nearby_t *n, int fd, uint32_t addr) {
    /* A `reach` stream came inside a channel that was let in already. */
    if (!tr_nearby_key_is_bluetooth(addr) && !tr_nearby_key_is_reach(addr) && !may_connect(n, addr, fd)) return false;
    tr_nearby_conn_t *c = claim_conn(n, fd, addr);
    if (c && tr_nearby_spawn(n, conn_main, c)) return true;
    if (c) release_conn(n, c);
    return false;
}
