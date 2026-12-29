#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"
#include "tr_reach.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

/* Opening a service channel, on the asked side and on the asking one. */

#define SAY_MS 10000
#define ANSWER_WAIT_MS 70000 /* longer than any device waits for its owner */

static const tr_nearby_service_t *find(tr_nearby_t *n, const char *name) {
    const tr_nearby_service_t *found = NULL;
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < n->service_count; ++i) {
        if (strcmp(n->services[i].name, name) == 0) found = &n->services[i];
    }
    pthread_mutex_unlock(&n->mu);
    return found;
}

void tr_nearby_set_fast_hook(tr_nearby_t *n, bool (*fn)(void *user, const char *device_id), void *user) {
    pthread_mutex_lock(&n->mu);
    n->fast_hook = fn;
    n->fast_user = user;
    pthread_mutex_unlock(&n->mu);
}

bool tr_nearby_try_fast(tr_nearby_t *n, const char *device_id) {
    pthread_mutex_lock(&n->mu);
    bool (*fn)(void *, const char *) = n->fast_hook;
    void *user = n->fast_user;
    pthread_mutex_unlock(&n->mu);
    return fn && fn(user, device_id);
}

bool tr_nearby_service_add(tr_nearby_t *n, const tr_nearby_service_t *service) {
    size_t len = service && service->name ? strlen(service->name) : 0;
    if (len == 0 || len > 15 || strspn(service->name, "abcdefghijklmnopqrstuvwxyz") != len || !service->judge ||
        !service->on_open || !service->on_packet || !service->on_close) {
        return false;
    }
    pthread_mutex_lock(&n->mu);
    bool ok = n->service_count < TR_NEARBY_SERVICES_MAX;
    for (size_t i = 0; i < n->service_count; ++i) ok = ok && strcmp(n->services[i].name, service->name) != 0;
    if (ok) n->services[n->service_count++] = *service;
    pthread_mutex_unlock(&n->mu);
    return ok;
}

void tr_nearby_service_stopping(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    const size_t count = n->service_count;
    pthread_mutex_unlock(&n->mu);
    for (size_t i = 0; i < count; ++i) { /* never changed once added */
        if (n->services[i].on_stop) n->services[i].on_stop(n->services[i].user);
    }
}

static bool removed(tr_nearby_t *n, const char *id) { return n->trust && tr_nearby_trust_removed(n->trust, id); }

static tr_nearby_relation_t relation(tr_nearby_t *n, const char *id) {
    if (tr_nearby_trusts(n, id)) return TR_NEARBY_OWN;
    return tr_nearby_is_friend(n, id) ? TR_NEARBY_FRIEND : TR_NEARBY_STRANGER;
}

/* ---- waiting for the owner ---- */

size_t tr_nearby_prompts(tr_nearby_t *n, tr_nearby_prompt_t *out, size_t cap) {
    size_t count = 0;
    uint64_t above = 0;
    pthread_mutex_lock(&n->mu);
    while (count < cap) {
        const tr_nearby_waiting_t *next = NULL;
        for (size_t i = 0; i < TR_NEARBY_PROMPTS_MAX; ++i) {
            const tr_nearby_waiting_t *w = &n->prompts[i];
            if (!w->used || w->dropped || w->answer != TR_NEARBY_ANSWER_NONE) continue;
            if (w->seq > above && (!next || w->seq < next->seq)) next = w;
        }
        if (!next) break;
        out[count++] = next->pub;
        above = next->seq;
    }
    pthread_mutex_unlock(&n->mu);
    return count;
}

bool tr_nearby_prompt_answer(tr_nearby_t *n, const char *prompt_id, bool accept) {
    bool ok = false;
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; prompt_id && i < TR_NEARBY_PROMPTS_MAX; ++i) {
        tr_nearby_waiting_t *w = &n->prompts[i];
        if (!w->used || w->dropped || w->answer != TR_NEARBY_ANSWER_NONE || strcmp(w->pub.id, prompt_id) != 0) continue;
        w->answer = accept ? TR_NEARBY_ANSWER_YES : TR_NEARBY_ANSWER_NO;
        (void)eventfd_write(w->answer_fd, 1);
        ok = true;
    }
    pthread_mutex_unlock(&n->mu);
    return ok;
}

/* The request's arguments as text, taken from a message that the wire code builds. */
static bool args_text(tr_jv_t *args, char *out, size_t cap) {
    tr_nearby_service_open_t open = {.service = "x", .name = "x", .args = args};
    char *json = tr_nearby_service_build(&open);
    const char *at = json ? strstr(json, "\"args\":") : NULL;
    bool ok = false;
    if (at) {
        at += strlen("\"args\":");
        size_t len = strlen(at) - 1; /* the end of the message */
        ok = len < cap;
        if (ok) snprintf(out, cap, "%.*s", (int)len, at);
    }
    free(json);
    return ok;
}

/* Takes a place among the requests that wait. Others get one, a paired device may have
 * several services waiting. NULL when full. */
static tr_nearby_waiting_t *wait_place(tr_nearby_t *n, const tr_nearby_prompt_t *init, uint32_t addr) {
    int answer_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (answer_fd < 0) return NULL;
    tr_nearby_waiting_t *w = NULL;
    bool busy = false;
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < TR_NEARBY_PROMPTS_MAX; ++i) {
        tr_nearby_waiting_t *other = &n->prompts[i];
        if (!other->used) w = other;
        else if (init->relation != TR_NEARBY_OWN)
            busy = busy || other->addr == addr || strcmp(other->pub.peer_id, init->peer_id) == 0;
    }
    if (busy) w = NULL;
    if (w) {
        *w = (tr_nearby_waiting_t){.pub = *init, .used = true, .answer_fd = answer_fd, .addr = addr,
                                   .seq = ++n->next_seq};
    }
    pthread_mutex_unlock(&n->mu);
    if (!w) close(answer_fd);
    return w;
}

static void prompts_changed(tr_nearby_t *n) {
    if (n->on_prompts) n->on_prompts(n->user);
}

/* NULL when the owner allowed it; otherwise why not. The asker must stay silent meanwhile. */
static const char *wait_for_owner(tr_nearby_t *n, tr_nearby_waiting_t *w, tr_nearby_tls_t *t) {
    int64_t deadline = tr_nearby_now_ms() + n->answer_timeout_ms;
    const char *why = "cancelled";
    for (;;) {
        if (tr_nearby_tls_peek(t) != TR_NEARBY_IO_TIMEOUT) break;
        tr_nearby_io_t io = tr_nearby_tls_wait(t, POLLIN, w->answer_fd, deadline);
        if (io == TR_NEARBY_IO_OK) continue;
        if (io == TR_NEARBY_IO_STOPPED) break;
        why = "timeout";
        break;
    }
    pthread_mutex_lock(&n->mu);
    if (w->dropped) why = "unpaired";
    else if (strcmp(why, "cancelled") != 0 && w->answer != TR_NEARBY_ANSWER_NONE) /* given at the last moment */
        why = w->answer == TR_NEARBY_ANSWER_YES ? NULL : "declined";
    close(w->answer_fd);
    w->used = false;
    pthread_mutex_unlock(&n->mu);
    prompts_changed(n);
    return why;
}

/* ---- asked ---- */

/* Judges, asks the owner when the service wants that, and sets `answer` on the way in. NULL when
 * let in; otherwise why not. */
static const char *admit(tr_nearby_t *n, tr_nearby_tls_t *t, const tr_nearby_service_t *s,
                         tr_nearby_service_ask_t *ask, tr_jv_t *args, bool was_removed, char **answer) {
    const char *reason = NULL;
    tr_nearby_verdict_t verdict = s->judge(s->user, ask, &reason, answer);
    if (verdict == TR_NEARBY_ASK_OWNER) {
        tr_nearby_prompt_t p = {.relation = ask->relation, .via_tailnet = ask->via_tailnet};
        snprintf(p.service, sizeof(p.service), "%s", s->name);
        memcpy(p.peer_id, ask->id, sizeof(p.peer_id));
        memcpy(p.name, ask->name, sizeof(p.name));
        memcpy(p.user, ask->user, sizeof(p.user));
        memcpy(p.type, ask->type, sizeof(p.type));
        memcpy(p.form, ask->form, sizeof(p.form));
        if (!tr_nearby_random_id(p.id)) return "unavailable";
        if (!args_text(args, p.args, sizeof(p.args))) return "invalid";
        tr_nearby_waiting_t *w = wait_place(n, &p, ask->addr);
        if (!w) return "busy";
        prompts_changed(n);
        const char *why = wait_for_owner(n, w, t);
        if (why) {
            if (strcmp(why, "unpaired") != 0) { /* a withdrawn request counts too */
                pthread_mutex_lock(&n->mu);
                tr_nearby_guard_strike(&n->guard, ask->addr, tr_nearby_now_ms());
                pthread_mutex_unlock(&n->mu);
            }
            return why;
        }
        /* The owner may have changed their mind, or the settings, in the meantime. */
        if (!tr_nearby_welcomes(n, ask->id) || (!was_removed && removed(n, ask->id))) return "hidden";
        ask->relation = relation(n, ask->id);
        free(*answer);
        *answer = NULL;
        reason = NULL;
        verdict = s->judge(s->user, ask, &reason, answer);
    }
    if (verdict == TR_NEARBY_TURN_AWAY) return reason ? reason : "unavailable";
    return NULL;
}

tr_nearby_channel_t *tr_nearby_service_asked(tr_nearby_t *n, tr_nearby_tls_t *t, const char *peer_id,
                                             uint32_t addr, const char *json, size_t len, const char *refusal,
                                             tr_nearby_accepted_t *out) {
    tr_nearby_service_open_t open = {0};
    const tr_nearby_service_t *s = NULL;
    tr_nearby_channel_t *c = NULL;
    char *answer = NULL, *reply = NULL;
    *out = (tr_nearby_accepted_t){0};
    tr_nearby_chat_forget();
    /* Only `chat` has a second way in while only paired devices may ask. */
    bool hidden = refusal && strcmp(refusal, "hidden") == 0;
    bool parsed = (!refusal || hidden) && tr_nearby_service_parse(json, len, &open);
    if (!refusal && !parsed) refusal = "invalid";
    if (hidden && parsed && strcmp(open.service, "chat") == 0 && tr_nearby_chat_admit(n, peer_id)) {
        pthread_mutex_lock(&n->mu);
        refusal = tr_nearby_guard_blocked(&n->guard, addr, tr_nearby_now_ms()) ? "limit" : NULL;
        pthread_mutex_unlock(&n->mu);
    }
    if (!refusal && !(s = find(n, open.service))) refusal = "unavailable";
    bool via_bt = tr_nearby_key_is_bluetooth(addr);
    if (!refusal && s->fast_only && via_bt) refusal = "slow";
    if (!refusal) {
        tr_nearby_service_ask_t *ask = &out->ask;
        ask->relation = relation(n, peer_id);
        ask->addr = addr;
        ask->via_bluetooth = via_bt;
        ask->via_tailnet = !via_bt && tr_nearby_in_tailnet_range(addr);
        ask->args = out->args = open.args;
        open.args = NULL;
        snprintf(ask->id, sizeof(ask->id), "%s", peer_id);
        memcpy(ask->name, open.name, sizeof(ask->name));
        memcpy(ask->user, open.user, sizeof(ask->user));
        memcpy(ask->type, open.device, sizeof(ask->type));
        memcpy(ask->form, open.form, sizeof(ask->form));
        tr_nearby_paired_t known;
        if (n->trust && tr_nearby_trust_find(n->trust, peer_id, &known)) { /* what the owner knows it as */
            memcpy(ask->name, known.name, sizeof(ask->name));
            if (known.user[0]) memcpy(ask->user, known.user, sizeof(ask->user));
        }
        out->removed = removed(n, peer_id);
        refusal = admit(n, t, s, ask, out->args, out->removed, &answer);
    }
    if (!refusal) {
        const char *limit_why = "limit";
        reply = tr_nearby_service_accept(answer);
        if (!reply || !tr_nearby_service_accepted(reply, strlen(reply), &out->answer_args)) refusal = "unavailable";
        else if (!(c = tr_nearby_channel_new(n, s, peer_id, true, via_bt, NULL, &limit_why))) refusal = limit_why;
    }
    if (c) {
        if (tr_nearby_frame_write(t, reply, SAY_MS) != TR_NEARBY_IO_OK) {
            tr_nearby_channel_discard(n, c);
            c = NULL;
        }
        reply = NULL;
    } else if (refusal && strcmp(refusal, "cancelled") != 0) { /* a gone asker hears nothing */
        char *no = tr_nearby_reply_build("refuse", refusal, 0);
        (void)tr_nearby_frame_write(t, no ? no : tr_nearby_reply_build("refuse", "unavailable", 0), SAY_MS);
    }
    free(reply);
    free(answer);
    tr_nearby_service_free(&open);
    if (!c) {
        tr_nearby_accepted_free(out);
        tr_nearby_tls_close(t, true);
    }
    return c;
}

void tr_nearby_accepted_free(tr_nearby_accepted_t *a) {
    tr_json_free(a->args);
    tr_json_free(a->answer_args);
    a->args = a->answer_args = NULL;
    a->ask.args = NULL;
}

/* ---- asking ---- */

typedef struct {
    tr_nearby_t *owner;
    tr_nearby_channel_t *channel;
    const tr_nearby_service_t *service;
    tr_nearby_target_t target;
    tr_nearby_accepted_t accepted; /* what on_open gets */
    char *message;
} job_t;

/* Empty when accepted; otherwise why not, in `reason` when it came from there. */
static const char *request(job_t *j, tr_nearby_tls_t *t, char reason[16]) {
    tr_nearby_service_ask_t *ask = &j->accepted.ask;
    bool tried_fast = false;
    if (j->service->fast_only && tr_nearby_routes_bt_only(j->target.routes)) {
        tried_fast = true;
        char nm[64], tp[8], us[64];
        if (!tr_nearby_try_fast(j->owner, j->target.id) ||
            !tr_nearby_target(j->owner, j->target.id, &j->target, nm, tp, us) ||
            tr_nearby_routes_bt_only(j->target.routes)) {
            return "slow";
        }
    }
    int route = -1;
    const char *unreached = tr_nearby_reach_route(j->owner, &j->target, t, &route);
    if (!unreached && j->service->fast_only && route == TR_NEARBY_BLUETOOTH) {
        tr_nearby_tls_close(t, false);
        char nm[64], tp[8], us[64];
        if (tried_fast || !tr_nearby_try_fast(j->owner, j->target.id) ||
            !tr_nearby_target(j->owner, j->target.id, &j->target, nm, tp, us)) {
            return "slow";
        }
        unreached = tr_nearby_reach_route(j->owner, &j->target, t, &route);
        if (!unreached && route == TR_NEARBY_BLUETOOTH) {
            tr_nearby_tls_close(t, false);
            return "slow";
        }
    }
    if (unreached) return unreached[0] ? unreached : "cancelled";
    ask->via_tailnet = route == TR_NEARBY_TAILNET;
    ask->via_bluetooth = route == TR_NEARBY_BLUETOOTH;
    if (!tr_nearby_channel_set_bt(j->owner, j->channel, ask->via_bluetooth)) {
        tr_nearby_tls_close(t, false);
        return "full";
    }
    struct sockaddr_in peer;
    socklen_t peer_len = sizeof(peer);
    /* A `reach` stream has no address: the device's guard key stands in. */
    if (route == TR_NEARBY_REACH) ask->addr = tr_nearby_reach_key(j->target.id);
    else if (getpeername(t->fd, (struct sockaddr *)&peer, &peer_len) == 0) ask->addr = peer.sin_addr.s_addr;
    char *message = j->message;
    j->message = NULL;
    tr_nearby_io_t io = tr_nearby_frame_write(t, message, SAY_MS);
    char *json = NULL;
    size_t len = 0;
    if (io == TR_NEARBY_IO_OK) io = tr_nearby_frame_read(t, &json, &len, tr_nearby_now_ms() + ANSWER_WAIT_MS);
    if (io != TR_NEARBY_IO_OK) {
        return io == TR_NEARBY_IO_STOPPED ? "cancelled" : io == TR_NEARBY_IO_TIMEOUT ? "timeout" : "connection";
    }
    const char *why = "invalid";
    tr_nearby_reply_t r;
    if (tr_nearby_service_accepted(json, len, &j->accepted.answer_args)) {
        why = "";
    } else if (tr_nearby_reply_parse(json, len, &r) && strcmp(r.type, "refuse") == 0 && r.reason[0]) {
        memcpy(reason, r.reason, sizeof(r.reason));
        why = reason;
    }
    free(json);
    return why;
}

static void *open_main(void *arg) {
    job_t *j = arg;
    tr_nearby_t *n = j->owner;
    tr_nearby_channel_t *c = j->channel;
    tr_nearby_tls_t t = {.fd = -1, .stop_fd = {n->stop_fd, tr_nearby_channel_wake_fd(c)}};
    char reason[16] = "";
    const char *why = request(j, &t, reason);
    if (!why[0]) {
        tr_nearby_channel_run(n, c, &t, &j->accepted);
    } else {
        /* A reason given by tr_nearby_channel_close() or _drop_device() comes first. */
        tr_nearby_channel_close(c, why);
        char closed[16];
        tr_nearby_channel_reason(c, closed);
        tr_nearby_tls_close(&t, false);
        j->service->on_close(j->service->user, c, closed);
        tr_nearby_channel_discard(n, c);
    }
    tr_nearby_accepted_free(&j->accepted);
    free(j->message);
    free(j);
    tr_nearby_worker_done(n);
    return NULL;
}

bool tr_nearby_channel_open(tr_nearby_t *n, const char *device_id, const char *service, const char *args_json,
                            void *tag, char out_id[17], char *err, size_t err_cap) {
    if (err_cap) err[0] = '\0';
    out_id[0] = '\0';
    job_t *j = calloc(1, sizeof(*j));
    char name[64], type[8], user[64];
    const char *why = NULL;
    if (!j) {
        why = "Not enough memory.";
    } else if (!(j->service = service ? find(n, service) : NULL)) {
        why = "That service is not available.";
    } else if (!(strcmp(j->service->name, "reach") == 0 &&
                 tr_reach_given_target(n, device_id, &j->target, name, type, user)) &&
               !tr_nearby_target(n, device_id, &j->target, name, type, user)) {
        why = "That device is no longer nearby.";
    } else {
        const char *args = args_json ? args_json : "{}";
        j->accepted.args = tr_json_parse(args, strlen(args));
        tr_nearby_service_open_t open = {.device = "desktop", .args = j->accepted.args};
        snprintf(open.service, sizeof(open.service), "%s", j->service->name);
        memcpy(open.name, n->name, sizeof(open.name));
        tr_nearby_own_user(n, open.user);
        if (tr_jv_is_obj(open.args)) j->message = tr_nearby_service_build(&open);
        if (!j->message) why = "That request cannot be sent.";
    }
    if (!why) {
        tr_nearby_service_ask_t *ask = &j->accepted.ask;
        j->owner = n;
        ask->args = j->accepted.args;
        ask->relation = relation(n, j->target.id);
        j->accepted.removed = removed(n, j->target.id);
        memcpy(ask->id, j->target.id, sizeof(ask->id));
        memcpy(ask->name, name, sizeof(ask->name));
        memcpy(ask->user, user, sizeof(ask->user));
        memcpy(ask->type, type, sizeof(ask->type));
        const char *limit_why = "limit";
        j->channel = tr_nearby_channel_new(n, j->service, j->target.id, false,
                                           tr_nearby_routes_bt_only(j->target.routes), tag, &limit_why);
        if (!j->channel) {
            why = strcmp(limit_why, "full") == 0
                      ? "Too many Bluetooth connections are open. Close one and try again."
                      : "Too many connections are open. Close one and try again.";
        }
    }
    if (!why) {
        /* Copied now: once the worker runs, the channel is its own. */
        memcpy(out_id, tr_nearby_channel_id(j->channel), 17);
        if (tr_nearby_spawn(n, open_main, j)) return true;
        out_id[0] = '\0';
        why = "The connection could not be started.";
        tr_nearby_channel_discard(n, j->channel);
    }
    if (j) {
        tr_nearby_accepted_free(&j->accepted);
        free(j->message);
        free(j);
    }
    snprintf(err, err_cap, "%s", why);
    return false;
}
