#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"
#include "tr_reach.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

/* The way to a listed device, for a transfer or a channel. */

#define CONNECT_MS 5000
#define FIRST_ROUTE_MS 2000 /* to reach the device on the local network when Tailscale remains */

/* As tr_nearby_reach(), by one route. `last`: no other one remains. */
static const char *reach(tr_nearby_t *n, const tr_nearby_target_t *to, tr_nearby_tls_t *t, int route, bool last) {
    const tr_nearby_route_t *r = &to->routes[route];
    int64_t start = tr_nearby_now_ms();
    int64_t deadline = start + (last ? CONNECT_MS : FIRST_ROUTE_MS);
    tr_nearby_io_t io;
    if (route == TR_NEARBY_REACH) { /* a stream is a socket like any other */
        t->ssl = NULL;
        t->broken = false;
        t->fd = r->given ? tr_reach_dial_given(n, to->id) : tr_reach_dial(n, r->via, to->id, deadline);
        io = t->fd >= 0 ? TR_NEARBY_IO_OK : TR_NEARBY_IO_LOST;
    } else {
        io = tr_nearby_dial(t, route, r, deadline);
    }
    if (io == TR_NEARBY_IO_STOPPED) return "";
    uint32_t local;
    if (io != TR_NEARBY_IO_OK ||
        (route == TR_NEARBY_TAILNET && !tr_nearby_through_tailnet(n, t->fd, inet_addr(r->ip), &local))) {
        return "unreachable";
    }
    io = tr_nearby_tls_handshake(t, n->ctx, false,
                                 last ? tr_nearby_now_ms() + TR_NEARBY_HANDSHAKE_MS : start + FIRST_ROUTE_MS);
    if (io == TR_NEARBY_IO_STOPPED) return "";
    if (io != TR_NEARBY_IO_OK) return "connection";
    char id[TR_NEARBY_ID_LEN + 1];
    return tr_nearby_tls_peer_id(t, id) && strcmp(id, to->id) == 0 ? NULL : "identity";
}

/* Priority order: LAN -> DIRECT -> TAILNET -> REACH -> BLUETOOTH. */
const char *tr_nearby_reach_route(tr_nearby_t *n, const tr_nearby_target_t *to, tr_nearby_tls_t *t, int *route_out) {
    const char *why = "unreachable";
    bool stranger = false;
    if (route_out) *route_out = -1;
    for (int route = 0; route < TR_NEARBY_ROUTES; ++route) {
        if (!tr_nearby_route_present(&to->routes[route], route)) continue;
        bool last = true;
        for (int k = route + 1; k < TR_NEARBY_ROUTES && last; ++k) {
            last = !tr_nearby_route_present(&to->routes[k], k);
        }
        why = reach(n, to, t, route, last);
        if (route_out) *route_out = route;
        if (!why || !why[0]) return why;
        stranger = stranger || strcmp(why, "identity") == 0;
        tr_nearby_tls_close(t, false);
    }
    return stranger ? "identity" : why;
}

const char *tr_nearby_reach(tr_nearby_t *n, const tr_nearby_target_t *to, tr_nearby_tls_t *t, bool *via_tailnet) {
    int route = -1;
    const char *why = tr_nearby_reach_route(n, to, t, &route);
    if (via_tailnet) *via_tailnet = route == TR_NEARBY_TAILNET;
    return why;
}

bool tr_nearby_target(tr_nearby_t *n, const char *device_id, tr_nearby_target_t *to, char name[64], char type[8],
                      char user[64]) {
    pthread_mutex_lock(&n->mu);
    const tr_nearby_seen_t *d = tr_nearby_listed_locked(n, device_id);
    if (d) {
        memcpy(to->id, d->found.id, sizeof(to->id));
        memcpy(to->routes, d->routes, sizeof(to->routes));
        snprintf(name, 64, "%s", d->found.name);
        snprintf(type, 8, "%s", strcmp(d->found.type, "phone") == 0 ? "phone" : "desktop");
        snprintf(user, 64, "%s", d->found.user);
    }
    pthread_mutex_unlock(&n->mu);
    return d != NULL;
}

const tr_nearby_seen_t *tr_nearby_listed_locked(const tr_nearby_t *n, const char *id) {
    for (size_t i = 0; id && i < n->device_count; ++i) {
        if (strcmp(n->devices[i].found.id, id) == 0) return &n->devices[i];
    }
    return NULL;
}
