#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"
#include "tr_reach.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#define MESH_LAN_RETRY_MS 60000
#define MESH_LAN_ASK_LIMIT_MS 3000
#define MESH_LAN_PROBES_PER_TICK 8
#define MESH_HINT_AGAIN_MS 10000
#define MESH_NEVER (INT64_MIN / 2)
#define MESH_DEVICES_PER_ADDR 8

static bool is_shareable_lan(uint32_t addr) {
    uint32_t h = ntohl(addr);
    return (h >> 24) != 127 && tr_nearby_ip_allowed(addr);
}

/* Loopback is a network of its own only when there is no other. With the lock held. */
static bool on_lan_locked(const tr_nearby_t *n, uint32_t addr) {
    return is_shareable_lan(addr) || (n->on_loopback && (ntohl(addr) >> 24) == 127);
}

static bool ip_in_list(const char list[][16], size_t count, const char *ip) {
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(list[i], ip) == 0) return true;
    }
    return false;
}

static bool is_own_ip_locked(const tr_nearby_t *n, uint32_t addr,
                             const tr_nearby_net_t *nets, size_t net_count) {
    if (n->own_tailnet_ip != 0 && addr == n->own_tailnet_ip) return true;
    for (size_t i = 0; i < net_count; ++i) {
        if (nets[i].addr == addr) return true;
    }
    return false;
}

void tr_nearby_mesh_fill_hello(tr_nearby_t *n, const char *exclude_id, tr_nearby_hello_t *hello) {
    if (!n || !hello) return;
    tr_nearby_net_t nets[TR_NEARBY_NETS_MAX];
    size_t net_count = tr_nearby_own_nets(nets, TR_NEARBY_NETS_MAX);
    hello->ip_count = 0;
    hello->peer_count = 0;

    for (size_t i = 0; i < net_count && hello->ip_count < TR_NEARBY_HELLO_IPS_MAX; ++i) {
        if (!is_shareable_lan(nets[i].addr)) continue;
        char ip[16];
        struct in_addr in = {.s_addr = nets[i].addr};
        if (inet_ntop(AF_INET, &in, ip, sizeof(ip)) && !ip_in_list(hello->ips, hello->ip_count, ip)) {
            memcpy(hello->ips[hello->ip_count++], ip, sizeof(ip));
        }
    }

    pthread_mutex_lock(&n->mu);
    if (n->own_tailnet_ip != 0 && tr_nearby_in_tailnet_range(n->own_tailnet_ip) &&
        hello->ip_count < TR_NEARBY_HELLO_IPS_MAX) {
        char ip[16];
        struct in_addr in = {.s_addr = n->own_tailnet_ip};
        if (inet_ntop(AF_INET, &in, ip, sizeof(ip)) && !ip_in_list(hello->ips, hello->ip_count, ip)) {
            memcpy(hello->ips[hello->ip_count++], ip, sizeof(ip));
        }
    }
    for (size_t i = 0; i < n->device_count && hello->peer_count < TR_NEARBY_HELLO_PEERS_MAX; ++i) {
        const tr_nearby_seen_t *d = &n->devices[i];
        if (exclude_id && exclude_id[0] && strcmp(d->found.id, exclude_id) == 0) continue;
        uint16_t port = d->routes[TR_NEARBY_LAN].port ? d->routes[TR_NEARBY_LAN].port
                                                      : d->routes[TR_NEARBY_TAILNET].port;
        if (port == 0) continue;
        tr_nearby_peer_hint_t hint = {.port = port};
        const int kinds[2] = {TR_NEARBY_LAN, TR_NEARBY_TAILNET};
        for (int k = 0; k < 2 && hint.ip_count < TR_NEARBY_PEER_IPS_MAX; ++k) {
            const tr_nearby_route_t *r = &d->routes[kinds[k]];
            if (r->port == 0 || !r->ip[0]) continue;
            struct in_addr in = {0};
            if (inet_pton(AF_INET, r->ip, &in) != 1) continue;
            bool ok = kinds[k] == TR_NEARBY_TAILNET ? tr_nearby_in_tailnet_range(in.s_addr)
                                                    : is_shareable_lan(in.s_addr);
            if (ok && !ip_in_list(hint.ips, hint.ip_count, r->ip)) {
                memcpy(hint.ips[hint.ip_count++], r->ip, sizeof(hint.ips[0]));
            }
        }
        if (hint.ip_count > 0) hello->peers[hello->peer_count++] = hint;
    }
    pthread_mutex_unlock(&n->mu);
}

static bool add_hint_locked(tr_nearby_t *n, uint32_t addr, uint16_t port, bool tailnet, int64_t now) {
    if (port == 0) return false;
    for (size_t i = 0; i < n->mesh_hint_count; ++i) {
        tr_nearby_mesh_hint_t *h = &n->mesh_hints[i];
        if (h->addr == addr && h->port == port) {
            bool fresh = h->misses >= TR_NEARBY_MESH_MISSES_MAX || now - h->seen_ms >= TR_NEARBY_MESH_TTL_MS;
            h->seen_ms = now;
            h->misses = 0;
            h->tailnet = tailnet;
            return fresh;
        }
    }
    size_t slot = n->mesh_hint_count;
    if (slot >= TR_NEARBY_MESH_HINTS_MAX) {
        slot = 0;
        for (size_t i = 1; i < TR_NEARBY_MESH_HINTS_MAX; ++i) {
            if (n->mesh_hints[i].seen_ms < n->mesh_hints[slot].seen_ms) slot = i;
        }
    } else {
        n->mesh_hint_count++;
    }
    n->mesh_hints[slot] = (tr_nearby_mesh_hint_t){
        .addr = addr, .port = port, .tailnet = tailnet, .seen_ms = now, .asked_ms = MESH_NEVER};
    return true;
}

static void record_ip_locked(tr_nearby_t *n, const char *ip_str, uint16_t port,
                             const tr_nearby_net_t *nets, size_t net_count,
                             int64_t now, bool *wake_tailnet, bool *wake_lan) {
    struct in_addr in = {0};
    if (inet_pton(AF_INET, ip_str, &in) != 1 || is_own_ip_locked(n, in.s_addr, nets, net_count)) return;
    bool tailnet = tr_nearby_in_tailnet_range(in.s_addr);
    bool lan = !tailnet && is_shareable_lan(in.s_addr);
    if (!tailnet && !lan) return;
    if (add_hint_locked(n, in.s_addr, port, tailnet, now)) {
        if (tailnet) *wake_tailnet = true;
        else *wake_lan = true;
    }
}

void tr_nearby_mesh_ingest(tr_nearby_t *n, uint32_t sender_addr, uint16_t sender_port,
                           const tr_nearby_hello_t *hello) {
    if (!n || !hello || (hello->ip_count == 0 && hello->peer_count == 0)) return;
    (void)sender_addr;
    tr_nearby_net_t nets[TR_NEARBY_NETS_MAX];
    size_t net_count = tr_nearby_own_nets(nets, TR_NEARBY_NETS_MAX);
    int64_t now = tr_nearby_tailnet_ms(n);
    bool wake_tailnet = false, wake_lan = false;

    pthread_mutex_lock(&n->mu);
    if (sender_port != 0) {
        for (size_t i = 0; i < hello->ip_count && i < TR_NEARBY_HELLO_IPS_MAX; ++i) {
            record_ip_locked(n, hello->ips[i], sender_port, nets, net_count, now, &wake_tailnet, &wake_lan);
        }
    }
    for (size_t i = 0; i < hello->peer_count && i < TR_NEARBY_HELLO_PEERS_MAX; ++i) {
        const tr_nearby_peer_hint_t *p = &hello->peers[i];
        if (p->port == 0) continue;
        for (size_t k = 0; k < p->ip_count && k < TR_NEARBY_PEER_IPS_MAX; ++k) {
            record_ip_locked(n, p->ips[k], p->port, nets, net_count, now, &wake_tailnet, &wake_lan);
        }
    }
    pthread_mutex_unlock(&n->mu);

    if (wake_tailnet) (void)eventfd_write(n->tailnet_wake_fd, 1);
    if (wake_lan) {
        uint64_t one = 1;
        ssize_t ignored = write(n->wake_fd, &one, sizeof(one));
        (void)ignored;
    }
}

static bool listed_at_locked(const tr_nearby_t *n, int kind, uint32_t addr, uint16_t port) {
    char ip[16];
    struct in_addr in = {.s_addr = addr};
    if (!inet_ntop(AF_INET, &in, ip, sizeof(ip))) return false;
    for (size_t i = 0; i < n->device_count; ++i) {
        const tr_nearby_route_t *r = &n->devices[i].routes[kind];
        if (r->port == port && strcmp(r->ip, ip) == 0) return true;
    }
    return false;
}

static bool in_flight_locked(const tr_nearby_t *n, uint32_t addr, uint16_t port) {
    for (size_t i = 0; i < TR_NEARBY_ASKS_MAX; ++i) {
        if (n->asks[i].used && n->asks[i].addr == addr && n->asks[i].port == port) return true;
    }
    return false;
}

bool tr_nearby_mesh_next_tailnet_locked(const tr_nearby_t *n, int64_t now_ms, int64_t retry_ms,
                                        uint32_t *addr, uint16_t *port, int64_t *due_ms) {
    bool found = false;
    for (size_t i = 0; i < n->mesh_hint_count; ++i) {
        const tr_nearby_mesh_hint_t *h = &n->mesh_hints[i];
        if (!h->tailnet || h->port == 0 || h->misses >= TR_NEARBY_MESH_MISSES_MAX) continue;
        if (now_ms - h->seen_ms >= TR_NEARBY_MESH_TTL_MS) continue;
        if (n->own_tailnet_ip != 0 && h->addr == n->own_tailnet_ip) continue;
        if (listed_at_locked(n, TR_NEARBY_TAILNET, h->addr, h->port) || in_flight_locked(n, h->addr, h->port)) {
            continue;
        }
        int64_t due = h->asked_ms + retry_ms;
        if (!found || due < *due_ms) {
            *addr = h->addr;
            *port = h->port;
            *due_ms = due;
            found = true;
        }
    }
    return found;
}

void tr_nearby_mesh_note_tailnet_locked(tr_nearby_t *n, uint32_t addr, uint16_t port, int64_t now_ms) {
    for (size_t i = 0; i < n->mesh_hint_count; ++i) {
        if (n->mesh_hints[i].addr == addr && n->mesh_hints[i].port == port) {
            n->mesh_hints[i].asked_ms = now_ms;
        }
    }
}

void tr_nearby_mesh_miss_locked(tr_nearby_t *n, uint32_t addr, uint16_t port, int64_t asked_ms) {
    for (size_t i = 0; i < n->mesh_hint_count; ++i) {
        tr_nearby_mesh_hint_t *h = &n->mesh_hints[i];
        if (h->addr == addr && h->port == port && h->seen_ms <= asked_ms) {
            if (h->misses < TR_NEARBY_MESH_MISSES_MAX) h->misses++;
        }
    }
}

void tr_nearby_heard_lan(tr_nearby_t *n, const char *id, const tr_nearby_hello_t *hello,
                         uint32_t addr, uint16_t port) {
    char ip[16];
    struct in_addr in = {.s_addr = addr};
    if (!n || !id || !hello || port == 0) return;
    pthread_mutex_lock(&n->mu);
    bool on_lan = on_lan_locked(n, addr);
    pthread_mutex_unlock(&n->mu);
    if (!on_lan) return;
    if (strcmp(id, n->identity.id) == 0 || !inet_ntop(AF_INET, &in, ip, sizeof(ip))) return;
    if (!tr_nearby_dial_allowed(n, addr)) return;

    int64_t now = tr_nearby_now_ms();
    bool changed = false;
    pthread_mutex_lock(&n->mu);
    size_t idx = n->device_count;
    for (size_t i = 0; i < n->device_count; ++i) {
        if (strcmp(n->devices[i].found.id, id) == 0) idx = i;
    }
    size_t same_ip = 0;
    for (size_t i = 0; i < n->device_count; ++i) {
        if (i != idx && n->devices[i].routes[TR_NEARBY_LAN].port != 0 &&
            strcmp(n->devices[i].routes[TR_NEARBY_LAN].ip, ip) == 0) same_ip++;
    }
    if (idx < TR_NEARBY_DEVICES_MAX && same_ip < MESH_DEVICES_PER_ADDR) {
        tr_nearby_seen_t *d = &n->devices[idx];
        if (idx == n->device_count) {
            n->device_count++;
            *d = (tr_nearby_seen_t){0};
            snprintf(d->found.id, sizeof(d->found.id), "%s", id);
        }
        if (!d->routes[TR_NEARBY_TAILNET].port) {
            snprintf(d->found.name, sizeof(d->found.name), "%s", hello->name);
            snprintf(d->found.type, sizeof(d->found.type), "%s", hello->device);
            memcpy(d->found.user, hello->user, sizeof(d->found.user));
        }
        tr_nearby_route_t *lan = &d->routes[TR_NEARBY_LAN];
        lan->port = port;
        lan->seen_ms = now;
        lan->asked_ms = now;
        snprintf(lan->ip, sizeof(lan->ip), "%s", ip);
        d->claimed = false;
        changed = true;
    }
    pthread_mutex_unlock(&n->mu);
    if (changed) tr_nearby_devices_changed(n);
}

void tr_nearby_mesh_hint(tr_nearby_t *n, uint32_t addr, uint16_t port) {
    bool due = false;
    pthread_mutex_lock(&n->mu);
    if (port != 0 && on_lan_locked(n, addr) && !listed_at_locked(n, TR_NEARBY_LAN, addr, port)) {
        int64_t now = tr_nearby_tailnet_ms(n);
        (void)add_hint_locked(n, addr, port, false, now);
        for (size_t i = 0; i < n->mesh_hint_count; ++i) {
            tr_nearby_mesh_hint_t *h = &n->mesh_hints[i];
            if (h->addr != addr || h->port != port) continue;
            due = h->asked_ms == MESH_NEVER || now - h->asked_ms >= MESH_HINT_AGAIN_MS;
            if (due) h->asked_ms = MESH_NEVER;
        }
    }
    pthread_mutex_unlock(&n->mu);
    if (due) {
        uint64_t one = 1;
        ssize_t ignored = write(n->wake_fd, &one, sizeof(one));
        (void)ignored;
    }
}

void tr_nearby_mesh_invite(tr_nearby_t *n, uint32_t addr, uint16_t port) {
    const bool tailnet = tr_nearby_in_tailnet_range(addr);
    if (port == 0 || (!tailnet && !is_shareable_lan(addr))) return;
    tr_nearby_net_t nets[TR_NEARBY_NETS_MAX];
    size_t net_count = tr_nearby_own_nets(nets, TR_NEARBY_NETS_MAX);
    pthread_mutex_lock(&n->mu);
    const bool take = !is_own_ip_locked(n, addr, nets, net_count) &&
                      !listed_at_locked(n, tailnet ? TR_NEARBY_TAILNET : TR_NEARBY_LAN, addr, port);
    if (take) {
        (void)add_hint_locked(n, addr, port, tailnet, tr_nearby_tailnet_ms(n));
        for (size_t i = 0; i < n->mesh_hint_count; ++i) {
            tr_nearby_mesh_hint_t *h = &n->mesh_hints[i];
            if (h->addr == addr && h->port == port) h->asked_ms = MESH_NEVER;
        }
    }
    pthread_mutex_unlock(&n->mu);
    if (!take) return;
    if (tailnet) {
        (void)eventfd_write(n->tailnet_wake_fd, 1);
    } else {
        uint64_t one = 1;
        ssize_t ignored = write(n->wake_fd, &one, sizeof(one));
        (void)ignored;
    }
}

static bool probe_lan_once(tr_nearby_t *n, uint32_t addr, uint16_t port) {
    char ip[16];
    struct in_addr in = {.s_addr = addr};
    if (!inet_ntop(AF_INET, &in, ip, sizeof(ip))) return false;
    tr_nearby_tls_t t = {.fd = -1, .stop_fd = {n->stop_fd, -1}};
    int64_t deadline = tr_nearby_now_ms() + MESH_LAN_ASK_LIMIT_MS;
    char id[TR_NEARBY_ID_LEN + 1];
    uint16_t own_port = tr_nearby_open_port(n);
    bool open = own_port && (!n->trust || tr_nearby_trust_who(n->trust) == TR_NEARBY_WHO_EVERYONE);
    bool met = false;
    if (!open) {
        SSL_CTX *once = tr_nearby_throwaway_context(&n->identity);
        met = once && tr_nearby_tcp_connect(&t, ip, port, deadline) == TR_NEARBY_IO_OK &&
              tr_nearby_tls_handshake(&t, once, false, deadline) == TR_NEARBY_IO_OK &&
              tr_nearby_tls_peer_id(&t, id);
        SSL_CTX_free(once);
        if (!met) {
            tr_nearby_tls_close(&t, false);
            return false;
        }
        open = own_port && tr_nearby_trusts(n, id) && tr_nearby_welcomes(n, id);
        if (open) tr_nearby_tls_close(&t, false);
    }
    if (open) {
        met = tr_nearby_tcp_connect(&t, ip, port, deadline) == TR_NEARBY_IO_OK &&
              tr_nearby_tls_handshake(&t, n->ctx, false, deadline) == TR_NEARBY_IO_OK &&
              tr_nearby_tls_peer_id(&t, id);
        if (!met) {
            tr_nearby_tls_close(&t, false);
            return false;
        }
    }
    tr_nearby_hello_t own = {.device = "desktop"}, peer;
    memcpy(own.name, n->name, sizeof(own.name));
    if (open) tr_nearby_own_user(n, own.user);
    /* Behind a router our address is the router's: naming a port there would list us wrongly. */
    own.port = open && tr_nearby_open_port(n) == own_port && tr_nearby_welcomes(n, id) &&
                       !tr_nearby_in_outer(n, addr)
                   ? own_port
                   : 0;
    if (own.port != 0) tr_nearby_mesh_fill_hello(n, id, &own);
    int64_t left = deadline - tr_nearby_now_ms();
    bool ok = left > 0 &&
              tr_nearby_frame_write(&t, tr_nearby_hello_build(&own, false), (int)left) == TR_NEARBY_IO_OK;
    char *json = NULL;
    size_t len = 0;
    ok = ok && tr_nearby_frame_read(&t, &json, &len, deadline) == TR_NEARBY_IO_OK &&
         tr_nearby_hello_parse(json, len, true, &peer);
    free(json);
    tr_nearby_tls_close(&t, false);
    if (ok) {
        tr_nearby_heard_lan(n, id, &peer, addr, port);
        tr_nearby_mesh_ingest(n, addr, port, &peer);
    }
    return ok;
}

bool tr_nearby_mesh_hello_reach(tr_nearby_t *n, const char *through, const char *id, tr_nearby_hello_t *peer) {
    bool open = !n->trust || tr_nearby_trust_who(n->trust) == TR_NEARBY_WHO_EVERYONE ||
                (tr_nearby_trusts(n, id) && tr_nearby_welcomes(n, id));
    SSL_CTX *once = open ? NULL : tr_nearby_throwaway_context(&n->identity);
    int64_t deadline = tr_nearby_now_ms() + MESH_LAN_ASK_LIMIT_MS;
    tr_nearby_tls_t t = {.fd = tr_reach_dial(n, through, id, deadline), .stop_fd = {n->stop_fd, -1}};
    char got[TR_NEARBY_ID_LEN + 1];
    bool ok = t.fd >= 0 && (open || once) &&
              tr_nearby_tls_handshake(&t, open ? n->ctx : once, false, deadline) == TR_NEARBY_IO_OK &&
              tr_nearby_tls_peer_id(&t, got) && strcmp(got, id) == 0;
    tr_nearby_hello_t own = {.device = "desktop"};
    memcpy(own.name, n->name, sizeof(own.name));
    if (open) tr_nearby_own_user(n, own.user);
    int64_t left = deadline - tr_nearby_now_ms();
    ok = ok && left > 0 &&
         tr_nearby_frame_write(&t, tr_nearby_hello_build(&own, false), (int)left) == TR_NEARBY_IO_OK;
    char *json = NULL;
    size_t len = 0;
    ok = ok && tr_nearby_frame_read(&t, &json, &len, deadline) == TR_NEARBY_IO_OK &&
         tr_nearby_hello_parse(json, len, true, peer);
    free(json);
    tr_nearby_tls_close(&t, false);
    SSL_CTX_free(once);
    return ok;
}

bool tr_nearby_mesh_tick_lan(tr_nearby_t *n) {
    if (!n) return false;
    tr_nearby_net_t nets[TR_NEARBY_NETS_MAX];
    size_t net_count = tr_nearby_dial_nets(n, nets, TR_NEARBY_NETS_MAX);

    struct {
        uint32_t addr;
        uint16_t port;
        bool is_hint;
    } todo[MESH_LAN_PROBES_PER_TICK];
    size_t count = 0;
    bool more = false;
    int64_t now = tr_nearby_now_ms();
    int64_t tnow = tr_nearby_tailnet_ms(n);

    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < n->mesh_hint_count; ++i) {
        tr_nearby_mesh_hint_t *h = &n->mesh_hints[i];
        if (h->tailnet || h->port == 0 || h->misses >= TR_NEARBY_MESH_MISSES_MAX) continue;
        if (tnow - h->seen_ms >= TR_NEARBY_MESH_TTL_MS) continue;
        if (!on_lan_locked(n, h->addr) || !tr_nearby_peer_allowed(h->addr, nets, net_count)) continue;
        if (tnow - h->asked_ms < MESH_LAN_RETRY_MS) continue;
        if (listed_at_locked(n, TR_NEARBY_LAN, h->addr, h->port)) continue;
        if (count == MESH_LAN_PROBES_PER_TICK) {
            more = true;
            break;
        }
        h->asked_ms = tnow;
        todo[count].addr = h->addr;
        todo[count].port = h->port;
        todo[count].is_hint = true;
        count++;
    }
    for (size_t i = 0; i < n->device_count && count < MESH_LAN_PROBES_PER_TICK; ++i) {
        tr_nearby_route_t *lan = &n->devices[i].routes[TR_NEARBY_LAN];
        struct in_addr in = {0};
        if (lan->port == 0 || inet_pton(AF_INET, lan->ip, &in) != 1) continue;
        if (!is_shareable_lan(in.s_addr) || !tr_nearby_peer_allowed(in.s_addr, nets, net_count)) continue;
        if (lan->asked_ms != 0 && now - lan->asked_ms < MESH_LAN_RETRY_MS) continue;
        lan->asked_ms = now;
        todo[count].addr = in.s_addr;
        todo[count].port = lan->port;
        todo[count].is_hint = false;
        count++;
    }
    pthread_mutex_unlock(&n->mu);

    for (size_t i = 0; i < count; ++i) {
        bool ok = probe_lan_once(n, todo[i].addr, todo[i].port);
        if (!ok && todo[i].is_hint) {
            pthread_mutex_lock(&n->mu);
            tr_nearby_mesh_miss_locked(n, todo[i].addr, todo[i].port, tnow);
            pthread_mutex_unlock(&n->mu);
        }
    }
    return more;
}
