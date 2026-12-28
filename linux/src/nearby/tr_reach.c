#define TR_NEARBY_INTERNAL
#define TR_REACH_INTERNAL
#include "tr_reach.h"
#include "tr_nearby_text.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

/* The service `reach`: who opens a channel, what each side lists, and the routes that follow. */

#define TICK_MS 500
#define PROVE_AGAIN_MS 10000
#define FIRST_DELAY_MS 5000
#define LONGEST_DELAY_MS 300000
#define STABLE_MS 60000
#define NODES_MAX 4

static bool everyone(tr_nearby_t *n) { return !n->trust || tr_nearby_trust_who(n->trust) == TR_NEARBY_WHO_EVERYONE; }

/* {"v":1,"node":bool,"all":bool}; `all`: everybody may see us, so we may be listed to others. */
void tr_reach_args_text(struct tr_reach *r, char out[64]) {
    pthread_mutex_lock(&r->mu);
    bool node = r->node;
    pthread_mutex_unlock(&r->mu);
    snprintf(out, 64, "{\"v\":1,\"node\":%s,\"all\":%s}", node ? "true" : "false",
             everyone(r->n) ? "true" : "false");
}

/* ---- routes ---- */

typedef struct {
    char id[TR_NEARBY_ID_LEN + 1], via[TR_NEARBY_ID_LEN + 1];
    char name[64], user[TR_NEARBY_USER_CAP], type[8];
} way_t;

static void add_way(way_t *ways, size_t *count, const char *id, const char *via, const char *name, const char *user,
                    const char *type) {
    for (size_t i = 0; i < *count; ++i) {
        if (strcmp(ways[i].id, id) == 0) return;
    }
    if (*count == TR_NEARBY_DEVICES_MAX) return;
    way_t *w = &ways[(*count)++];
    snprintf(w->id, sizeof(w->id), "%s", id);
    snprintf(w->via, sizeof(w->via), "%s", via);
    snprintf(w->name, sizeof(w->name), "%s", name);
    snprintf(w->user, sizeof(w->user), "%s", user);
    snprintf(w->type, sizeof(w->type), "%s", type);
}

static void apply_locked(tr_nearby_t *n, const way_t *ways, size_t count) {
    for (size_t i = 0; i < n->device_count; ++i) n->devices[i].routes[TR_NEARBY_REACH] = (tr_nearby_route_t){0};
    for (size_t k = 0; k < count; ++k) {
        size_t i = 0;
        while (i < n->device_count && strcmp(n->devices[i].found.id, ways[k].id) != 0) ++i;
        if (i == TR_NEARBY_DEVICES_MAX) continue;
        tr_nearby_seen_t *d = &n->devices[i];
        if (i == n->device_count) {
            n->device_count++;
            *d = (tr_nearby_seen_t){0};
            snprintf(d->found.id, sizeof(d->found.id), "%s", ways[k].id);
        }
        bool other = false;
        for (int j = 0; j < TR_NEARBY_ROUTES; ++j) other = other || tr_nearby_route_present(&d->routes[j], j);
        if (!other) {
            snprintf(d->found.name, sizeof(d->found.name), "%s", ways[k].name);
            snprintf(d->found.type, sizeof(d->found.type), "%s", ways[k].type);
            snprintf(d->found.user, sizeof(d->found.user), "%s", ways[k].user);
        }
        tr_nearby_route_t *route = &d->routes[TR_NEARBY_REACH];
        route->seen_ms = tr_nearby_now_ms();
        snprintf(route->via, sizeof(route->via), "%s", ways[k].via);
    }
    for (size_t i = n->device_count; i-- > 0;) {
        bool any = false;
        for (int j = 0; j < TR_NEARBY_ROUTES; ++j) any = any || tr_nearby_route_present(&n->devices[i].routes[j], j);
        if (any) continue;
        n->device_count--;
        memmove(&n->devices[i], &n->devices[i + 1], (n->device_count - i) * sizeof(n->devices[0]));
    }
}

/* The route `reach` of every device: its own channel first, else who passes on to it. */
void tr_reach_sync_routes(struct tr_reach *r) {
    way_t *ways = calloc(TR_NEARBY_DEVICES_MAX, sizeof(*ways));
    if (!ways) return;
    size_t count = 0;
    pthread_mutex_lock(&r->sync_mu);
    pthread_mutex_lock(&r->mu);
    for (size_t i = 0; i < REACH_LINKS_MAX; ++i) {
        const reach_link_t *l = r->links[i];
        if (l && !l->dead && !l->dup && !l->hidden) add_way(ways, &count, l->device, "", l->name, l->user, l->type);
    }
    for (size_t i = 0; i < REACH_GIVEN_MAX; ++i) {
        const reach_given_t *g = &r->given[i];
        if (g->until_ms) add_way(ways, &count, g->peer.id, "", g->peer.name, g->peer.user, g->peer.type);
    }
    for (size_t i = 0; i < REACH_LINKS_MAX; ++i) {
        const reach_link_t *l = r->links[i];
        for (size_t k = 0; l && !l->dead && !l->dup && !l->far && k < l->claim_count; ++k) {
            const reach_claim_t *c = &l->claims[k];
            if (c->proved) add_way(ways, &count, c->id, l->device, c->name, c->user, c->type);
        }
    }
    pthread_mutex_unlock(&r->mu);
    pthread_mutex_lock(&r->n->mu);
    apply_locked(r->n, ways, count);
    pthread_mutex_unlock(&r->n->mu);
    pthread_mutex_unlock(&r->sync_mu);
    free(ways);
    tr_nearby_devices_changed(r->n);
}

/* ---- the channels we open ---- */

static reach_want_t *want_locked(struct tr_reach *r, const char *id) {
    reach_want_t *spare = NULL;
    for (size_t i = 0; i < TR_NEARBY_DEVICES_MAX; ++i) {
        reach_want_t *w = &r->wants[i];
        if (strcmp(w->id, id) == 0) return w;
        if (!w->pending && (!spare || (spare->id[0] && w->next_ms < spare->next_ms))) spare = w;
    }
    if (spare) {
        *spare = (reach_want_t){0};
        snprintf(spare->id, sizeof(spare->id), "%s", id);
    }
    return spare;
}

/* A channel to this device ended or did not open: 5, 10, 20 ... 300 s. */
static void later_locked(struct tr_reach *r, const char *id, bool stable) {
    reach_want_t *w = want_locked(r, id);
    if (!w) return;
    w->pending = false;
    w->delay_ms = stable || !w->delay_ms ? FIRST_DELAY_MS : w->delay_ms * 2;
    if (w->delay_ms > LONGEST_DELAY_MS) w->delay_ms = LONGEST_DELAY_MS;
    w->next_ms = tr_nearby_now_ms() + w->delay_ms;
}

static bool is_node_locked(const struct tr_reach *r, const char *id) {
    for (size_t i = 0; i < r->node_count; ++i) {
        if (strcmp(r->nodes[i], id) == 0) return true;
    }
    for (size_t i = 0; i < REACH_LINKS_MAX; ++i) {
        const reach_link_t *l = r->links[i];
        for (size_t k = 0; l && k < l->claim_count; ++k) {
            if (l->claims[k].node && strcmp(l->claims[k].id, id) == 0) return true;
        }
    }
    return false;
}

typedef struct {
    char id[TR_NEARBY_ID_LEN + 1];
    bool outer;
    int rank; /* own, friend, other */
} near_t;

static int by_rank(const void *a, const void *b) { return ((const near_t *)a)->rank - ((const near_t *)b)->rank; }

/* (a) devices reached in an outer network, (b) up to four nodes, own ones first. */
static void open_wanted(struct tr_reach *r) {
    tr_nearby_t *n = r->n;
    near_t near[TR_NEARBY_DEVICES_MAX];
    uint32_t lan[TR_NEARBY_DEVICES_MAX];
    size_t count = 0;
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < n->device_count; ++i) {
        const tr_nearby_route_t *route = n->devices[i].routes;
        if (!route[TR_NEARBY_LAN].port && !route[TR_NEARBY_DIRECT].port && !route[TR_NEARBY_TAILNET].port) continue;
        struct in_addr in = {0};
        lan[count] = route[TR_NEARBY_LAN].port && inet_pton(AF_INET, route[TR_NEARBY_LAN].ip, &in) == 1 ? in.s_addr : 0;
        near[count] = (near_t){0};
        memcpy(near[count++].id, n->devices[i].found.id, sizeof(near[0].id));
    }
    pthread_mutex_unlock(&n->mu);
    for (size_t i = 0; i < count; ++i) {
        near[i].outer = lan[i] && tr_nearby_in_outer(n, lan[i]);
        near[i].rank = tr_nearby_trusts(n, near[i].id) ? 0 : tr_nearby_is_friend(n, near[i].id) ? 1 : 2;
    }
    qsort(near, count, sizeof(near[0]), by_rank);
    size_t nodes = 0;
    for (size_t i = 0; i < count; ++i) {
        pthread_mutex_lock(&r->mu);
        const reach_link_t *l = tr_reach_link_locked(r, near[i].id);
        bool node = (l && l->node) || is_node_locked(r, near[i].id);
        bool take = node && nodes < NODES_MAX;
        nodes += take;
        reach_want_t *w = !l && (near[i].outer || take) ? want_locked(r, near[i].id) : NULL;
        bool go = w && !w->pending && tr_nearby_now_ms() >= w->next_ms;
        if (go) w->pending = true;
        pthread_mutex_unlock(&r->mu);
        if (!go) continue;
        char args[64], id[17], err[96];
        tr_reach_args_text(r, args);
        if (!tr_nearby_channel_open(n, near[i].id, "reach", args, NULL, id, err, sizeof(err))) {
            pthread_mutex_lock(&r->mu);
            later_locked(r, near[i].id, false);
            pthread_mutex_unlock(&r->mu);
        }
    }
}

/* Says hello to one claimed device through who claims it. True when there was one to try. */
static bool prove_one(struct tr_reach *r) {
    int64_t now = tr_nearby_now_ms();
    char id[TR_NEARBY_ID_LEN + 1] = "", via[TR_NEARBY_ID_LEN + 1];
    pthread_mutex_lock(&r->mu);
    for (size_t i = 0; i < REACH_LINKS_MAX && !id[0]; ++i) {
        reach_link_t *l = r->links[i];
        for (size_t k = 0; l && !l->dead && !l->dup && k < l->claim_count && !id[0]; ++k) {
            reach_claim_t *c = &l->claims[k];
            if (c->proved || (c->tried_ms && now - c->tried_ms < PROVE_AGAIN_MS) || tr_reach_link_locked(r, c->id)) {
                continue;
            }
            c->tried_ms = now;
            memcpy(id, c->id, sizeof(id));
            memcpy(via, l->device, sizeof(via));
        }
    }
    pthread_mutex_unlock(&r->mu);
    if (!id[0]) return false;
    tr_nearby_hello_t peer;
    if (!tr_nearby_mesh_hello_reach(r->n, via, id, &peer)) return true;
    pthread_mutex_lock(&r->mu);
    reach_link_t *l = tr_reach_link_locked(r, via);
    for (size_t k = 0; l && k < l->claim_count; ++k) {
        reach_claim_t *c = &l->claims[k];
        if (strcmp(c->id, id) != 0) continue;
        c->proved = true;
        snprintf(c->name, sizeof(c->name), "%s", peer.name); /* its own words, with its key */
        memcpy(c->user, peer.user, sizeof(c->user));
        snprintf(c->type, sizeof(c->type), "%s", peer.device);
    }
    pthread_mutex_unlock(&r->mu);
    tr_reach_sync_routes(r);
    return true;
}

static void *reach_main(void *arg) {
    struct tr_reach *r = arg;
    tr_nearby_t *n = r->n;
    for (;;) {
        struct pollfd p[2] = {{.fd = n->stop_fd, .events = POLLIN}, {.fd = r->wake_fd, .events = POLLIN}};
        (void)poll(p, 2, TICK_MS);
        if (p[0].revents) break;
        if (p[1].revents) {
            eventfd_t drained;
            (void)eventfd_read(r->wake_fd, &drained);
        }
        tr_reach_review(r);
        open_wanted(r);
        tr_reach_send_lists(r);
        if (prove_one(r)) tr_reach_want(n);
    }
    tr_nearby_worker_done(n);
    return NULL;
}

/* ---- the service ---- */

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason, char **answer) {
    struct tr_reach *r = user;
    if (tr_jv_i64(tr_jv_get(ask->args, "v"), 0) != 1) {
        *reason = "invalid";
    } else if (!everyone(r->n) && ask->relation == TR_NEARBY_STRANGER) {
        *reason = "hidden";
    } else {
        char args[64];
        tr_reach_args_text(r, args);
        *answer = strdup(args);
        return TR_NEARBY_LET_IN;
    }
    return TR_NEARBY_TURN_AWAY;
}

/* One channel for each pair: the one opened by the smaller id stays. */
static void settle_pair_locked(struct tr_reach *r, reach_link_t *l) {
    for (size_t i = 0; i < REACH_LINKS_MAX; ++i) {
        reach_link_t *o = r->links[i];
        if (!o || o == l || o->dead || o->dup || strcmp(o->device, l->device) != 0) continue;
        bool smaller_is_us = strcmp(r->n->identity.id, l->device) < 0;
        /* Opened by the same side again: the new one stays. */
        reach_link_t *out = o->incoming == l->incoming ? o : (l->incoming == smaller_is_us ? l : o);
        out->dup = true;
        tr_nearby_channel_close(out->ch, "ended");
    }
}

static void on_open(void *user, tr_nearby_channel_t *c, const tr_nearby_service_ask_t *ask, const tr_jv_t *answer) {
    struct tr_reach *r = user;
    bool incoming = tr_nearby_channel_incoming(c);
    const tr_jv_t *theirs = incoming ? ask->args : answer;
    reach_link_t *l = calloc(1, sizeof(*l));
    int wake = l ? eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK) : -1;
    if (wake < 0) {
        free(l);
        tr_nearby_channel_close(c, "ended");
        return;
    }
    l->r = r;
    l->ch = tr_nearby_channel_ref(c);
    l->incoming = incoming;
    l->refs = 2; /* the table and the pump */
    l->wake_fd = wake;
    l->next_s = incoming ? 2 : 1;
    l->opened_ms = l->tokens_ms = tr_nearby_now_ms();
    l->node = tr_jv_bool(tr_jv_get(theirs, "node"), false);
    l->all = tr_jv_bool(tr_jv_get(theirs, "all"), false);
    l->wan = tr_nearby_key_is_reach(ask->addr); /* a stream passed on never carries `reach` */
    l->far = l->wan && !tr_nearby_trusts(r->n, ask->id) && !tr_nearby_is_friend(r->n, ask->id);
    l->hidden = l->far && incoming;
    for (int i = 0; i < REACH_STREAMS_MAX; ++i) l->st[i].fd = -1;
    memcpy(l->device, ask->id, sizeof(l->device));
    tr_nearby_display_name(ask->name, l->name, sizeof(l->name));
    snprintf(l->user, sizeof(l->user), "%s", ask->user);
    snprintf(l->type, sizeof(l->type), "%s", strcmp(ask->type, "phone") == 0 ? "phone" : "desktop");
    size_t at = 0;
    pthread_mutex_lock(&r->mu);
    if (!incoming) tr_reach_forget_locked(r, l->device); /* the link lists it from here on */
    while (at < REACH_LINKS_MAX && r->links[at]) ++at;
    if (at < REACH_LINKS_MAX) {
        r->links[at] = l;
        settle_pair_locked(r, l);
    }
    pthread_mutex_unlock(&r->mu);
    if (at == REACH_LINKS_MAX || !tr_nearby_spawn(r->n, tr_reach_pump, l)) {
        pthread_mutex_lock(&r->mu);
        if (at == REACH_LINKS_MAX) tr_reach_link_unref_locked(l); /* the table never had it */
        tr_reach_link_unref_locked(l);
        pthread_mutex_unlock(&r->mu);
        tr_nearby_channel_close(c, "ended");
        return;
    }
    tr_reach_sync_routes(r);
    tr_reach_want(r->n);
}

static void on_packet(void *user, tr_nearby_channel_t *c, uint8_t kind, const uint8_t *data, size_t len) {
    struct tr_reach *r = user;
    if (kind == REACH_DATA || kind == REACH_DGRAM) {
        tr_reach_data(r, c, kind, data, len);
        return;
    }
    if (kind != TR_NEARBY_PACKET_JSON) return;
    tr_jv_t *m = tr_json_parse((const char *)data, len);
    if (strcmp(tr_jv_str(tr_jv_get(m, "t"), ""), "list") == 0) {
        tr_reach_take_list(r, c, tr_jv_get(m, "devices"));
        tr_reach_sync_routes(r);
        tr_reach_want(r->n);
    } else {
        tr_reach_message(r, c, m);
    }
    tr_json_free(m);
}

static void on_close(void *user, tr_nearby_channel_t *c, const char *reason) {
    struct tr_reach *r = user;
    (void)reason;
    pthread_mutex_lock(&r->mu);
    reach_link_t *l = tr_reach_link_of_locked(r, c);
    bool dup = l && l->dup;
    if (!tr_nearby_channel_incoming(c)) {
        reach_want_t *w = want_locked(r, tr_nearby_channel_device(c));
        if (w && dup) w->pending = false;
        else later_locked(r, tr_nearby_channel_device(c), l && tr_nearby_now_ms() - l->opened_ms >= STABLE_MS);
    }
    for (size_t i = 0; l && i < REACH_LINKS_MAX; ++i) {
        if (r->links[i] != l) continue;
        r->links[i] = NULL;
        tr_reach_link_end_locked(l);
        tr_reach_link_unref_locked(l);
    }
    pthread_mutex_unlock(&r->mu);
    bool given = !tr_nearby_channel_incoming(c) && tr_reach_drop_given(r, tr_nearby_channel_device(c));
    if (l || given) tr_reach_sync_routes(r);
}

bool tr_reach_is_wan(tr_nearby_t *n, const char *device_id) {
    struct tr_reach *r = n->reach;
    if (!r) return false;
    bool wan = false;
    pthread_mutex_lock(&r->mu);
    for (size_t i = 0; i < REACH_LINKS_MAX && !wan; ++i) {
        const reach_link_t *l = r->links[i];
        wan = l && !l->dead && !l->dup && l->wan && strcmp(l->device, device_id) == 0;
    }
    pthread_mutex_unlock(&r->mu);
    return wan;
}

void tr_reach_want(tr_nearby_t *n) {
    if (n->reach) (void)eventfd_write(n->reach->wake_fd, 1);
}

void tr_reach_set_node(tr_nearby_t *n, bool node) {
    if (!n->reach) return;
    pthread_mutex_lock(&n->reach->mu);
    n->reach->node = node;
    pthread_mutex_unlock(&n->reach->mu);
}

bool tr_reach_add(tr_nearby_t *n) {
    struct tr_reach *r = calloc(1, sizeof(*r));
    if (!r || (r->wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK)) < 0) {
        free(r);
        return false;
    }
    r->n = n;
    for (size_t i = 0; i < REACH_GIVEN_MAX; ++i) r->given[i].fd = -1;
    pthread_mutex_init(&r->mu, NULL);
    pthread_mutex_init(&r->sync_mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&r->changed, &attr);
    pthread_condattr_destroy(&attr);
    n->reach = r;
    const tr_nearby_service_t service = {.name = "reach", .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = r};
    return tr_nearby_service_add(n, &service);
}

/* The thread starts once the engine has its stop descriptor. */
bool tr_reach_run(tr_nearby_t *n) { return n->reach && tr_nearby_spawn(n, reach_main, n->reach); }

void tr_reach_free(tr_nearby_t *n) {
    struct tr_reach *r = n->reach;
    if (!r) return;
    n->reach = NULL;
    for (size_t i = 0; i < REACH_GIVEN_MAX; ++i) {
        if (r->given[i].until_ms) tr_reach_forget_locked(r, r->given[i].peer.id);
    }
    close(r->wake_fd);
    pthread_cond_destroy(&r->changed);
    pthread_mutex_destroy(&r->sync_mu);
    pthread_mutex_destroy(&r->mu);
    free(r);
}
