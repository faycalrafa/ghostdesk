#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"
#include "tr_nearby_direct.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>

bool tr_nearby_service_spawn(tr_nearby_t *n, void *(*fn)(void *), void *arg) { return tr_nearby_spawn(n, fn, arg); }

void tr_nearby_service_done(tr_nearby_t *n) { tr_nearby_worker_done(n); }

int tr_nearby_stop_fd(const tr_nearby_t *n) { return n->stop_fd; }

static size_t index_locked(const tr_nearby_t *n, const char *id) {
    size_t i = 0;
    while (i < n->device_count && strcmp(n->devices[i].found.id, id) != 0) ++i;
    return i;
}

bool tr_nearby_direct_add(tr_nearby_t *n, const char *id, const char *name, const char *type, const char *ip,
                          uint16_t port, char own_ip[46]) {
    struct in_addr in;
    if (own_ip) own_ip[0] = '\0';
    if (!port || inet_pton(AF_INET, ip, &in) != 1 || !tr_nearby_ip_allowed(in.s_addr)) return false;
    tr_nearby_target_t to = {0};
    snprintf(to.id, sizeof(to.id), "%s", id);
    tr_nearby_route_t route = {.port = port, .seen_ms = tr_nearby_now_ms()};
    snprintf(route.ip, sizeof(route.ip), "%s", ip);
    to.routes[TR_NEARBY_DIRECT] = route;
    tr_nearby_tls_t t = {.fd = -1, .stop_fd = {n->stop_fd, -1}};
    int used = -1;
    if (tr_nearby_reach_route(n, &to, &t, &used) != NULL) {
        tr_nearby_tls_close(&t, false);
        return false;
    }
    struct sockaddr_in own = {0};
    socklen_t len = sizeof(own);
    if (own_ip && getsockname(t.fd, (struct sockaddr *)&own, &len) == 0 && own.sin_family == AF_INET) {
        (void)inet_ntop(AF_INET, &own.sin_addr, own_ip, 46);
    }
    tr_nearby_tls_close(&t, false);

    pthread_mutex_lock(&n->mu);
    size_t i = index_locked(n, id);
    bool room = i < TR_NEARBY_DEVICES_MAX;
    if (room) {
        tr_nearby_seen_t *d = &n->devices[i];
        if (i == n->device_count) {
            n->device_count++;
            *d = (tr_nearby_seen_t){0};
            snprintf(d->found.id, sizeof(d->found.id), "%s", id);
            snprintf(d->found.name, sizeof(d->found.name), "%s", name);
            snprintf(d->found.type, sizeof(d->found.type), "%s", type);
        }
        d->routes[TR_NEARBY_DIRECT] = route;
    }
    pthread_mutex_unlock(&n->mu);
    if (room) tr_nearby_devices_changed(n);
    return room;
}

void tr_nearby_direct_drop(tr_nearby_t *n, const char *id) {
    bool changed = false;
    pthread_mutex_lock(&n->mu);
    size_t i = index_locked(n, id);
    if (i < n->device_count && n->devices[i].routes[TR_NEARBY_DIRECT].port) {
        tr_nearby_seen_t *d = &n->devices[i];
        d->routes[TR_NEARBY_DIRECT] = (tr_nearby_route_t){0};
        bool other = false;
        for (int k = 0; k < TR_NEARBY_ROUTES; ++k) other = other || tr_nearby_route_present(&d->routes[k], k);
        if (!other) {
            n->device_count--;
            memmove(d, d + 1, (n->device_count - i) * sizeof(*d));
        }
        changed = true;
    }
    pthread_mutex_unlock(&n->mu);
    if (changed) tr_nearby_devices_changed(n);
}

bool tr_nearby_direct_busy(tr_nearby_t *n, const char *id) {
    bool busy = false;
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < TR_NEARBY_CHANNELS_MAX && !busy; ++i) {
        const tr_nearby_channel_t *c = n->channels[i];
        if (!c || tr_nearby_channel_via_bluetooth(c) || strcmp(tr_nearby_channel_device(c), id) != 0) continue;
        const char *s = tr_nearby_channel_service(c);
        busy = strcmp(s, "folder") == 0 || strcmp(s, "av") == 0 || strcmp(s, "cast") == 0;
    }
    for (size_t i = 0; i < TR_NEARBY_TRANSFERS_MAX && !busy; ++i) {
        const tr_nearby_entry_t *e = &n->transfers[i];
        busy = e->seq && !e->finished && !e->pub.via_bluetooth && strcmp(e->pub.peer_id, id) == 0;
    }
    for (size_t i = 0; i < TR_NEARBY_ACCESS_MAX && !busy; ++i) {
        const tr_nearby_request_t *r = &n->requests[i];
        busy = r->seq && !r->finished && strcmp(r->pub.peer_id, id) == 0;
    }
    pthread_mutex_unlock(&n->mu);
    return busy;
}
