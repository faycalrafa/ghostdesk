#include "gd_node_internal.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The node's thread: it follows the list of devices and `reach`, and opens the channels that are
 * needed. */

#define TICK_MS 500
#define OPENS_PER_TICK 8

static node_link_t *link_to(gd_node_t *n, const char *device) {
    for (size_t i = 0; i < NODE_LINKS; ++i) {
        if (n->links[i].ch && strcmp(n->links[i].device, device) == 0) return &n->links[i];
    }
    return NULL;
}

/* Is there a reason to open a channel to this device? */
static bool needed(gd_node_t *n, const node_peer_t *p) {
    bool *sent;
    gd_node_done_t *done;
    size_t count = gd_node_store_done_list(n->store, &done);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(done[i].gdev, p->id) == 0) return true;
    }
    if (p->node && gd_node_give_for(n, p->id, &sent)) return true;
    if (!n->on) return false;
    return !p->greeted || (p->node && p->told < gd_node_store_rev(n->store)) || gd_node_for_device(n, p->id);
}

static void follow_devices(gd_node_t *n, const tr_nearby_device_t *list, size_t count) {
    for (size_t i = 0; i < NODE_PEERS; ++i) {
        node_peer_t *p = &n->peers[i];
        size_t k = 0;
        while (k < count && strcmp(list[k].id, p->id) != 0) ++k;
        if (!p->id[0] || k < count || !p->online) continue;
        if (link_to(n, p->id)) continue; /* it is talking to us */
        if (p->node) {
            gd_node_log(&n->log, "lost", NULL, p->id, NULL, -1);
            n->dirty = true;
            p->online = p->greeted = p->opening = false;
            p->told = 0;
        } else {
            *p = (node_peer_t){0};
        }
    }
    for (size_t k = 0; k < count; ++k) {
        node_peer_t *p = NULL, *spare = NULL;
        for (size_t i = 0; i < NODE_PEERS && !p; ++i) {
            if (strcmp(n->peers[i].id, list[k].id) == 0) p = &n->peers[i];
            else if (!spare && !n->peers[i].id[0]) spare = &n->peers[i];
        }
        if (!p && (p = spare)) {
            *p = (node_peer_t){.online = true};
            memcpy(p->id, list[k].id, sizeof(p->id));
        }
        if (!p) continue;
        if (!p->online) p->online = true, p->next_ms = 0, n->dirty = true;
        snprintf(p->name, sizeof(p->name), "%s", list[k].name);
        p->rank = list[k].paired ? TR_NEARBY_OWN : list[k].friend_ ? TR_NEARBY_FRIEND : TR_NEARBY_STRANGER;
    }
}

/* Where the device is on the local network, for the registry. */
static void endpoint(tr_nearby_t *n, const char *id, char out[64]) {
    out[0] = '\0';
    pthread_mutex_lock(&n->mu);
    const tr_nearby_seen_t *d = tr_nearby_listed_locked(n, id);
    if (d && d->routes[TR_NEARBY_LAN].port) {
        snprintf(out, 64, "%s:%u", d->routes[TR_NEARBY_LAN].ip, (unsigned)d->routes[TR_NEARBY_LAN].port);
    }
    pthread_mutex_unlock(&n->mu);
}

/* What `reach` says about nodes, who may be listed, and what `reach` is told back. */
static void follow_reach(gd_node_t *n) {
    tr_reach_peer_t peers[32];
    size_t count = tr_reach_peers(n->n, peers, 32);
    char ep[32][64];
    for (size_t i = 0; i < count; ++i) endpoint(n->n, peers[i].id, ep[i]);
    tr_reach_peer_t list[64];
    char nodes[16][TR_NEARBY_ID_LEN + 1], from[TR_NEARBY_ID_LEN + 1];
    size_t listed = 0, node_count = 0;
    int64_t now = tr_nearby_now_ms();
    bool passed = tr_reach_passed(n->n, from);
    pthread_mutex_lock(&n->mu);
    if (passed) gd_node_log(&n->log, "passing", NULL, from, NULL, -1), n->dirty = true;
    for (size_t i = 0; i < count; ++i) {
        for (size_t k = 0; peers[i].node && k < NODE_PEERS; ++k) {
            node_peer_t *p = &n->peers[k];
            if (p->node || strcmp(p->id, peers[i].id) != 0) continue;
            p->node = true;
            gd_node_log(&n->log, "node", NULL, p->id, NULL, -1);
            n->dirty = true;
        }
        if (!peers[i].all) continue;
        node_reg_t *e = gd_node_slot(n->seen, NODE_SEEN_MAX, peers[i].id);
        e->peer = peers[i];
        e->at_ms = now;
        memcpy(e->ep, ep[i], sizeof(e->ep));
    }
    for (size_t i = 0; n->on && i < NODE_REG_MAX && listed < 64; ++i) {
        if (n->reg[i].peer.id[0] && now - n->reg[i].at_ms <= NODE_REG_MS) list[listed++] = n->reg[i].peer;
    }
    for (size_t i = 0; i < NODE_PEERS && node_count < 16; ++i) {
        const node_peer_t *p = &n->peers[i];
        if (p->id[0] && p->node && p->online) memcpy(nodes[node_count++], p->id, sizeof(nodes[0]));
    }
    pthread_mutex_unlock(&n->mu);
    tr_reach_registry(n->n, list, listed);
    tr_reach_nodes(n->n, (const char (*)[TR_NEARBY_ID_LEN + 1])nodes, node_count);
}

static void tick(gd_node_t *n) {
    tr_nearby_device_t *list = calloc(TR_NEARBY_DEVICES_MAX, sizeof(*list));
    if (!list) return;
    size_t count = tr_nearby_devices(n->n, list, TR_NEARBY_DEVICES_MAX), opens = 0;
    char open[OPENS_PER_TICK][TR_NEARBY_ID_LEN + 1], args[32];
    int64_t now = tr_nearby_now_ms();
    pthread_mutex_lock(&n->mu);
    follow_devices(n, list, count);
    gd_node_store_expire(n->store, gd_node_wall_ms() / 1000, gd_node_gone, n);
    gd_node_assign_gives(n);
    gd_node_pump_all_locked(n);
    for (size_t i = 0; i < NODE_PEERS && opens < OPENS_PER_TICK; ++i) {
        node_peer_t *p = &n->peers[i];
        if (!p->id[0] || !p->online || p->opening || now < p->next_ms || link_to(n, p->id) || !needed(n, p)) continue;
        p->opening = true;
        memcpy(open[opens++], p->id, sizeof(open[0]));
    }
    snprintf(args, sizeof(args), "{\"v\":1,\"node\":%s}", n->on ? "true" : "false");
    pthread_mutex_unlock(&n->mu);
    free(list);
    for (size_t i = 0; i < opens; ++i) {
        char id[17], err[96];
        if (tr_nearby_channel_open(n->n, open[i], "node", args, NULL, id, err, sizeof(err))) continue;
        pthread_mutex_lock(&n->mu);
        for (size_t k = 0; k < NODE_PEERS; ++k) {
            if (strcmp(n->peers[k].id, open[i]) != 0) continue;
            n->peers[k].opening = false;
            n->peers[k].next_ms = tr_nearby_now_ms() + 5000;
        }
        pthread_mutex_unlock(&n->mu);
    }
    follow_reach(n);
    gd_node_wan_tick(n);
    pthread_mutex_lock(&n->mu);
    bool dirty = n->dirty;
    n->dirty = false;
    pthread_mutex_unlock(&n->mu);
    if (dirty) gd_services_changed(n->services);
}

void *gd_node_tick(void *arg) {
    gd_node_t *n = arg;
    tr_nearby_t *engine = n->n;
    for (;;) {
        struct pollfd p = {.fd = engine->stop_fd, .events = POLLIN};
        (void)poll(&p, 1, TICK_MS);
        if (p.revents) break;
        tick(n);
    }
    tr_nearby_worker_done(engine);
    return NULL;
}
