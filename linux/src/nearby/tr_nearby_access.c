#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

#include <openssl/crypto.h>

/* Asking to control a computer, on both sides. */

#define SAY_MS 10000
#define ANSWER_WAIT_MS 70000 /* longer than any computer waits for its owner */

/* ---- the list ---- */

/* Takes the place of the oldest request that is over. NULL when all run, when an incoming
 * one would be one too many, or out of resources. */
static tr_nearby_request_t *add(tr_nearby_t *n, const tr_nearby_access_t *init, uint32_t addr) {
    char id[17];
    if (!tr_nearby_random_id(id)) return NULL;
    int stop_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK), answer_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    bool asks = init->incoming && init->state == TR_NEARBY_ACCESS_WAITING;
    /* Checked and added under one lock, or two requests could both pass. */
    pthread_mutex_lock(&n->mu);
    bool busy = asks && tr_nearby_busy_locked(n, init->peer_id, addr);
    tr_nearby_request_t *r = NULL;
    for (size_t i = 0; i < TR_NEARBY_ACCESS_MAX; ++i) {
        tr_nearby_request_t *c = &n->requests[i];
        if ((!c->seq || c->finished) && (!r || c->seq < r->seq)) r = c;
    }
    if (busy || stop_fd < 0 || answer_fd < 0) r = NULL;
    if (r) {
        *r = (tr_nearby_request_t){.pub = *init, .seq = ++n->next_seq, .stop_fd = stop_fd,
                                   .answer_fd = answer_fd, .addr = addr};
        memcpy(r->pub.id, id, sizeof(id));
    }
    pthread_mutex_unlock(&n->mu);
    if (!r) {
        if (stop_fd >= 0) close(stop_fd);
        if (answer_fd >= 0) close(answer_fd);
    }
    return r;
}

static void report(tr_nearby_t *n, tr_nearby_request_t *r) {
    pthread_mutex_lock(&n->mu);
    tr_nearby_access_t copy = r->pub;
    pthread_mutex_unlock(&n->mu);
    if (n->on_access) n->on_access(n->user, &copy);
}

/* The last state: from here on the place may be taken by another request. */
static void finish(tr_nearby_t *n, tr_nearby_request_t *r, tr_nearby_tls_t *t, tr_nearby_access_state_t state,
                   const char *reason) {
    t->stop_fd[1] = -1;
    pthread_mutex_lock(&n->mu);
    close(r->stop_fd);
    close(r->answer_fd);
    r->stop_fd = r->answer_fd = -1;
    r->pub.state = state;
    snprintf(r->pub.reason, sizeof(r->pub.reason), "%s", reason);
    r->finished = true;
    tr_nearby_access_t copy = r->pub;
    pthread_mutex_unlock(&n->mu);
    if (n->on_access) n->on_access(n->user, &copy);
}

static tr_nearby_request_t *running_locked(tr_nearby_t *n, const char *id) {
    for (size_t i = 0; id && i < TR_NEARBY_ACCESS_MAX; ++i) {
        tr_nearby_request_t *r = &n->requests[i];
        if (r->seq && !r->finished && strcmp(r->pub.id, id) == 0) return r;
    }
    return NULL;
}

bool tr_nearby_access_answer(tr_nearby_t *n, const char *access_id, bool accept) {
    pthread_mutex_lock(&n->mu);
    tr_nearby_request_t *r = running_locked(n, access_id);
    bool ok = r && r->pub.incoming && r->pub.state == TR_NEARBY_ACCESS_WAITING && r->answer == TR_NEARBY_ANSWER_NONE;
    if (ok) {
        r->answer = accept ? TR_NEARBY_ANSWER_YES : TR_NEARBY_ANSWER_NO;
        (void)eventfd_write(r->answer_fd, 1);
    }
    pthread_mutex_unlock(&n->mu);
    return ok;
}

bool tr_nearby_access_cancel(tr_nearby_t *n, const char *access_id) {
    pthread_mutex_lock(&n->mu);
    tr_nearby_request_t *r = running_locked(n, access_id);
    if (r) (void)eventfd_write(r->stop_fd, 1);
    pthread_mutex_unlock(&n->mu);
    return r != NULL;
}

bool tr_nearby_access_drop(tr_nearby_t *n, const char *peer_id) {
    bool any = false;
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < TR_NEARBY_ACCESS_MAX; ++i) {
        tr_nearby_request_t *r = &n->requests[i];
        if (!r->seq || r->finished || !r->pub.incoming || strcmp(r->pub.peer_id, peer_id) != 0) continue;
        (void)eventfd_write(r->stop_fd, 1);
        any = true;
    }
    pthread_mutex_unlock(&n->mu);
    return any;
}

size_t tr_nearby_accesses(tr_nearby_t *n, tr_nearby_access_t *out, size_t cap) {
    size_t count = 0;
    uint64_t below = UINT64_MAX;
    pthread_mutex_lock(&n->mu);
    while (count < cap) {
        const tr_nearby_request_t *next = NULL;
        for (size_t i = 0; i < TR_NEARBY_ACCESS_MAX; ++i) {
            const tr_nearby_request_t *r = &n->requests[i];
            if (r->seq && r->seq < below && (!next || r->seq > next->seq)) next = r;
        }
        if (!next) break;
        out[count++] = next->pub;
        below = next->seq;
    }
    pthread_mutex_unlock(&n->mu);
    return count;
}

/* ---- asked ---- */

static int take_answer(tr_nearby_t *n, tr_nearby_request_t *r) {
    pthread_mutex_lock(&n->mu);
    int answer = r->answer;
    if (answer == TR_NEARBY_ANSWER_NONE) r->answer = TR_NEARBY_ANSWER_LATE;
    pthread_mutex_unlock(&n->mu);
    return answer;
}

/* Empty when allowed; "cancelled" when the asker withdrew. It must stay silent. */
static const char *wait_for_owner(tr_nearby_t *n, tr_nearby_request_t *r, tr_nearby_tls_t *t) {
    int64_t deadline = tr_nearby_now_ms() + n->answer_timeout_ms;
    for (;;) {
        tr_nearby_io_t io = tr_nearby_tls_peek(t);
        if (io != TR_NEARBY_IO_TIMEOUT) return "cancelled";
        io = tr_nearby_tls_wait(t, POLLIN, r->answer_fd, deadline);
        if (io == TR_NEARBY_IO_OK) continue;
        if (io == TR_NEARBY_IO_STOPPED) return "cancelled";
        int answer = take_answer(n, r);
        return answer == TR_NEARBY_ANSWER_YES ? "" : answer == TR_NEARBY_ANSWER_NO ? "declined" : "timeout";
    }
}

static bool removed(tr_nearby_t *n, const char *id) { return n->trust && tr_nearby_trust_removed(n->trust, id); }

/* Remembers a friend that gets in without asking; false when there is no place left. */
static bool let_in_add(tr_nearby_t *n, const char *id) {
    tr_nearby_let_in_t *l = &n->let_in;
    pthread_mutex_lock(&n->mu);
    size_t i = 0;
    while (i < l->count && strcmp(l->id[i], id) != 0) ++i;
    const bool ok = i < TR_NEARBY_LET_IN_MAX;
    if (ok && i == l->count) snprintf(l->id[l->count++], sizeof(l->id[0]), "%s", id);
    pthread_mutex_unlock(&n->mu);
    return ok;
}

void tr_nearby_friends_control_check(tr_nearby_t *n) {
    tr_nearby_let_in_t now;
    pthread_mutex_lock(&n->mu);
    now = n->let_in;
    pthread_mutex_unlock(&n->mu);
    for (size_t i = 0; i < now.count; ++i) {
        if (tr_nearby_lets_control(n, now.id[i])) continue;
        bool ours = false;
        pthread_mutex_lock(&n->mu);
        tr_nearby_let_in_t *l = &n->let_in;
        for (size_t k = 0; k < l->count && !ours; ++k) {
            if (strcmp(l->id[k], now.id[i]) != 0) continue;
            memmove(l->id[k], l->id[--l->count], sizeof(l->id[0]));
            ours = true;
        }
        pthread_mutex_unlock(&n->mu);
        /* Paired by now: it keeps what it has. */
        if (ours && !tr_nearby_trusts(n, now.id[i]) && n->on_unpaired) {
            n->on_unpaired(n->user, now.id[i], TR_NEARBY_PARTED_ACCOUNT);
        }
    }
}

/* Makes the permission; the reason why not, or NULL. `unasked`: the owner was not asked, as the
 * device was paired or belongs to a friend that may control without asking. */
static const char *permit(tr_nearby_t *n, const tr_nearby_request_t *r, bool unasked, tr_nearby_access_ask_t *ask,
                          tr_nearby_access_grant_t *grant) {
    /* The owner may have changed their mind until this very moment. */
    if (!tr_nearby_welcomes(n, ask->id)) return "hidden";
    ask->paired = tr_nearby_trusts(n, ask->id);
    const bool friendly = unasked && !ask->paired;
    if (friendly && (!tr_nearby_lets_control(n, ask->id) || !let_in_add(n, ask->id))) return "declined";
    bool was_removed = removed(n, ask->id);
    memcpy(ask->name, r->pub.name, sizeof(ask->name));
    if (!n->grant || !n->grant(n->user, ask, grant)) return "unavailable";
    /* Removed while it was made: the end of its permissions may have come before this one. */
    if ((ask->paired && !tr_nearby_trusts(n, ask->id)) || (!was_removed && removed(n, ask->id)) ||
        (friendly && !tr_nearby_lets_control(n, ask->id))) {
        if (n->on_unpaired) n->on_unpaired(n->user, ask->id, TR_NEARBY_PARTED_ACCOUNT);
        OPENSSL_cleanse(grant, sizeof(*grant));
        return "hidden";
    }
    if (ask->via_tailnet && grant->url[0]) { /* only the address that Tailscale serves reaches back */
        grant->port = 0;
        OPENSSL_cleanse(grant->token, sizeof(grant->token));
    }
    return NULL;
}

void tr_nearby_access_asked(tr_nearby_t *n, tr_nearby_tls_t *t, const char *peer_id, uint32_t addr,
                            const char *json, size_t len, const char *refusal) {
    tr_nearby_connect_t c;
    tr_nearby_request_t *r = NULL;
    bool paired = tr_nearby_trusts(n, peer_id);
    const bool unasked = paired || tr_nearby_lets_control(n, peer_id);
    if (!refusal && tr_nearby_key_is_bluetooth(addr)) refusal = "unavailable";
    if (!refusal && !tr_nearby_connect_parse(json, len, &c)) refusal = "invalid";
    if (!refusal) {
        /* Who waits for nobody is never one too many. */
        tr_nearby_access_t init = {.incoming = !unasked, .state = TR_NEARBY_ACCESS_WAITING};
        snprintf(init.peer_id, sizeof(init.peer_id), "%s", peer_id);
        memcpy(init.name, c.name, sizeof(init.name));
        memcpy(init.user, c.user, sizeof(init.user));
        memcpy(init.type, c.device, sizeof(init.type));
        tr_nearby_paired_t known;
        if (paired && tr_nearby_trust_find(n->trust, peer_id, &known)) {
            memcpy(init.name, known.name, sizeof(init.name));
            if (known.user[0]) memcpy(init.user, known.user, sizeof(init.user));
        }
        r = add(n, &init, addr);
        if (!r) refusal = "busy";
    }
    if (!r) {
        (void)tr_nearby_frame_write(t, tr_nearby_reply_build("refuse", refusal, 0), SAY_MS);
        tr_nearby_tls_close(t, true);
        return;
    }
    pthread_mutex_lock(&n->mu);
    r->pub.incoming = true;
    if (unasked) r->answer = TR_NEARBY_ANSWER_LATE; /* there is nothing to answer */
    pthread_mutex_unlock(&n->mu);
    t->stop_fd[1] = r->stop_fd;

    const char *why = "";
    if (!unasked) {
        report(n, r);
        why = wait_for_owner(n, r, t);
        if (why[0]) { /* a withdrawn request counts too */
            pthread_mutex_lock(&n->mu);
            tr_nearby_guard_strike(&n->guard, addr, tr_nearby_now_ms());
            pthread_mutex_unlock(&n->mu);
        }
    }
    tr_nearby_access_ask_t ask = {.addr = addr, .via_tailnet = tr_nearby_in_tailnet_range(addr)};
    tr_nearby_access_grant_t grant = {0};
    snprintf(ask.id, sizeof(ask.id), "%s", peer_id);
    memcpy(ask.user, r->pub.user, sizeof(ask.user));
    memcpy(ask.type, r->pub.type, sizeof(ask.type));
    if (!why[0]) {
        const char *problem = permit(n, r, unasked, &ask, &grant);
        why = problem ? problem : "";
    }
    char *reply = why[0] ? NULL : tr_nearby_access_build(&grant);
    if (!why[0] && !reply) why = "unavailable";
    OPENSSL_cleanse(&grant, sizeof(grant));

    bool gone = strcmp(why, "cancelled") == 0;
    tr_nearby_access_state_t state = !why[0]                      ? TR_NEARBY_ACCESS_GRANTED
                                     : gone                       ? TR_NEARBY_ACCESS_FAILED
                                     : strcmp(why, "unavailable") ? TR_NEARBY_ACCESS_REFUSED
                                                                  : TR_NEARBY_ACCESS_FAILED;
    finish(n, r, t, state, why);
    if (gone && !tr_nearby_trusts(n, peer_id) && n->trust && tr_nearby_trust_removed(n->trust, peer_id)) {
        reply = tr_nearby_reply_build("refuse", "hidden", 0); /* removed while it waited */
    } else if (why[0] && !gone) {
        reply = tr_nearby_reply_build("refuse", why, 0);
    }
    if (reply) (void)tr_nearby_frame_write(t, reply, SAY_MS);
    tr_nearby_tls_close(t, true);
}

/* ---- asking ---- */

typedef struct {
    tr_nearby_t *owner;
    tr_nearby_request_t *request;
    tr_nearby_target_t target;
} job_t;

/* The address of this connection with the port and token, or else the served address. */
static bool finished_url(const tr_nearby_tls_t *t, const tr_nearby_access_grant_t *g, bool via_tailnet,
                         char *out, size_t cap) {
    struct sockaddr_in peer;
    socklen_t len = sizeof(peer);
    char ip[INET_ADDRSTRLEN];
    if (via_tailnet && g->url[0]) {
        return snprintf(out, cap, "%s", g->url) < (int)cap;
    }
    if (g->port) {
        if (getpeername(t->fd, (struct sockaddr *)&peer, &len) != 0 || peer.sin_family != AF_INET ||
            !inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip))) {
            return false;
        }
        return snprintf(out, cap, "http://%s:%u/t/%s", ip, g->port, g->token) < (int)cap;
    }
    return g->url[0] && snprintf(out, cap, "%s", g->url) < (int)cap;
}

static tr_nearby_access_state_t broken_off(tr_nearby_io_t io, const char **why) {
    *why = io == TR_NEARBY_IO_STOPPED ? "cancelled" : io == TR_NEARBY_IO_TIMEOUT ? "timeout" : "connection";
    return TR_NEARBY_ACCESS_FAILED;
}

static bool bluetooth_only(const tr_nearby_target_t *to) {
    for (int k = 0; k < TR_NEARBY_BLUETOOTH; ++k) {
        if (tr_nearby_route_present(&to->routes[k], k)) return false;
    }
    return tr_nearby_route_present(&to->routes[TR_NEARBY_BLUETOOTH], TR_NEARBY_BLUETOOTH);
}

static tr_nearby_access_state_t ask(job_t *j, tr_nearby_tls_t *t, const char **why, char reason[16],
                                    char *url, size_t cap) {
    tr_nearby_t *n = j->owner;
    int route = -1;
    const char *unreached = tr_nearby_reach_route(n, &j->target, t, &route);
    if (unreached) {
        *why = unreached[0] ? unreached : "cancelled";
        return TR_NEARBY_ACCESS_FAILED;
    }
    if (route == TR_NEARBY_BLUETOOTH) {
        *why = "unavailable";
        return TR_NEARBY_ACCESS_REFUSED;
    }
    bool via_tailnet = route == TR_NEARBY_TAILNET;
    tr_nearby_connect_t c = {.device = "desktop"};
    memcpy(c.name, n->name, sizeof(c.name));
    tr_nearby_own_user(n, c.user);
    tr_nearby_io_t io = tr_nearby_frame_write(t, tr_nearby_connect_build(&c), SAY_MS);
    if (io != TR_NEARBY_IO_OK) return broken_off(io, why);
    char *json = NULL;
    size_t len = 0;
    io = tr_nearby_frame_read(t, &json, &len, tr_nearby_now_ms() + ANSWER_WAIT_MS);
    if (io != TR_NEARBY_IO_OK) return broken_off(io, why);
    tr_nearby_access_grant_t g;
    tr_nearby_reply_t r;
    tr_nearby_access_state_t state = TR_NEARBY_ACCESS_FAILED;
    *why = "invalid";
    if (tr_nearby_access_parse(json, len, &g)) {
        if (finished_url(t, &g, via_tailnet, url, cap)) state = TR_NEARBY_ACCESS_GRANTED, *why = "";
    } else if (tr_nearby_reply_parse(json, len, &r) && strcmp(r.type, "refuse") == 0 && r.reason[0]) {
        memcpy(reason, r.reason, sizeof(r.reason));
        *why = reason;
        state = TR_NEARBY_ACCESS_REFUSED;
    }
    OPENSSL_cleanse(&g, sizeof(g));
    OPENSSL_cleanse(json, len);
    free(json);
    return state;
}

static void *connect_main(void *arg) {
    job_t *j = arg;
    tr_nearby_t *n = j->owner;
    tr_nearby_tls_t t = {.fd = -1, .stop_fd = {n->stop_fd, j->request->stop_fd}};
    report(n, j->request);
    const char *why = "";
    char reason[16] = "", url[256] = "", name[64], type[8], user[64];
    tr_nearby_access_state_t state = TR_NEARBY_ACCESS_FAILED;
    /* The screen needs a fast route: over Bluetooth alone, one is opened first. */
    if (bluetooth_only(&j->target) && (!tr_nearby_try_fast(n, j->target.id) ||
                                       !tr_nearby_target(n, j->target.id, &j->target, name, type, user) ||
                                       bluetooth_only(&j->target))) {
        why = "unavailable";
    } else {
        state = ask(j, &t, &why, reason, url, sizeof(url));
    }
    pthread_mutex_lock(&n->mu);
    memcpy(j->request->pub.url, url, sizeof(url));
    pthread_mutex_unlock(&n->mu);
    finish(n, j->request, &t, state, why);
    tr_nearby_tls_close(&t, false);
    OPENSSL_cleanse(url, sizeof(url));
    free(j);
    tr_nearby_worker_done(n);
    return NULL;
}

bool tr_nearby_connect(tr_nearby_t *n, const char *device_id, char out_access_id[17], char *err, size_t err_cap) {
    if (err_cap) err[0] = '\0';
    out_access_id[0] = '\0';
    job_t *j = calloc(1, sizeof(*j));
    tr_nearby_access_t init = {.state = TR_NEARBY_ACCESS_WAITING};
    const char *why = NULL;
    if (!j) {
        why = "Not enough memory.";
    } else if (!tr_nearby_target(n, device_id, &j->target, init.name, init.type, init.user)) {
        why = "That device is no longer nearby.";
    } else if (strcmp(init.type, "desktop") != 0) {
        why = "Only a computer can be controlled.";
    } else if (bluetooth_only(&j->target) && !n->fast_hook) {
        why = "unavailable";
    } else {
        j->owner = n;
        memcpy(init.peer_id, j->target.id, sizeof(init.peer_id));
        j->request = add(n, &init, 0);
        if (!j->request) why = "Too many connections are waiting. Try again when one ends.";
    }
    if (!why) {
        /* Copied now: once the worker runs, the request is its own. */
        memcpy(out_access_id, j->request->pub.id, 17);
        if (tr_nearby_spawn(n, connect_main, j)) return true;
        out_access_id[0] = '\0';
        why = "The connection could not be started.";
        tr_nearby_tls_t none = {.fd = -1, .stop_fd = {-1, -1}};
        finish(n, j->request, &none, TR_NEARBY_ACCESS_FAILED, "");
    }
    free(j);
    snprintf(err, err_cap, "%s", why);
    return false;
}
