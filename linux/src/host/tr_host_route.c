#include "tr_host_route.h"
#include "tr_tailscale.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>

#define ROUTE_PICK_MAX 8

size_t gd_route_local(gd_route_t *out, size_t max) {
    struct ifaddrs *all = NULL;
    if (!out || getifaddrs(&all) != 0) return 0;
    size_t n = 0;
    for (const struct ifaddrs *a = all; a && n < max; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET) continue;
        if (!(a->ifa_flags & IFF_UP) || (a->ifa_flags & IFF_LOOPBACK)) continue;
        const struct sockaddr_in *addr = (const struct sockaddr_in *)(const void *)a->ifa_addr;
        const struct sockaddr_in *mask = (const struct sockaddr_in *)(const void *)a->ifa_netmask;
        gd_route_t *r = &out[n];
        if (!inet_ntop(AF_INET, &addr->sin_addr, r->ip, sizeof(r->ip))) continue;
        r->mask = mask ? mask->sin_addr.s_addr : 0;
        r->prio = tr_tailscale_iface_priority(a->ifa_name, r->ip);
        ++n;
    }
    freeifaddrs(all);
    return n;
}

/* "a.b.c.d" or "a.b.c.d:port", nothing else. */
static bool parse_peer(const char *peer, uint32_t *out) {
    if (!peer) return false;
    size_t len = strcspn(peer, ":");
    char host[16];
    if (len >= sizeof(host)) return false;
    memcpy(host, peer, len);
    host[len] = '\0';
    if (peer[len] == ':') {
        const char *port = peer + len + 1;
        size_t digits = strspn(port, "0123456789");
        if (digits == 0 || digits > 5 || port[digits] != '\0') return false;
    }
    struct in_addr in;
    if (inet_pton(AF_INET, host, &in) != 1) return false;
    *out = in.s_addr;
    return true;
}

bool gd_route_lan_of(const char *peer, const gd_route_t *l, size_t n, char ip[16]) {
    uint32_t them;
    if (!parse_peer(peer, &them)) return false;
    for (size_t i = 0; i < n; ++i) {
        uint32_t own;
        if (l[i].prio != 2 || l[i].mask == 0 || !parse_peer(l[i].ip, &own)) continue;
        if (((them ^ own) & l[i].mask) != 0) continue;
        snprintf(ip, 16, "%s", l[i].ip);
        return true;
    }
    return false;
}

static void add(char out[8][64], size_t *count, const char *ip) {
    for (size_t i = 0; i < *count; ++i) {
        if (strcmp(out[i], ip) == 0) return;
    }
    if (*count < ROUTE_PICK_MAX) snprintf(out[(*count)++], 64, "%s", ip);
}

static void add_prio(char out[8][64], size_t *count, const gd_route_t *l, size_t n, int prio) {
    for (size_t i = 0; i < n; ++i) {
        if (l[i].prio == prio) add(out, count, l[i].ip);
    }
}

size_t gd_route_pick(const char *caller, const char *tailnet_ip, const char *peer_lan,
                     const gd_route_t *l, size_t n, char out[8][64], bool *lan) {
    size_t count = 0;
    char near_ip[16];
    bool tailnet = tailnet_ip && tailnet_ip[0];
    *lan = false;
    if (gd_route_lan_of(caller, l, n, near_ip)) {
        *lan = true;
        add(out, &count, near_ip);
        add_prio(out, &count, l, n, 2);
        add_prio(out, &count, l, n, 0);
        add_prio(out, &count, l, n, 1);
    } else if (tailnet) {
        if (gd_route_lan_of(peer_lan, l, n, near_ip)) {
            *lan = true;
            add(out, &count, near_ip);
        }
        add(out, &count, tailnet_ip);
    } else {
        for (int prio = 0; prio <= 2; ++prio) add_prio(out, &count, l, n, prio);
    }
    if (count == 0) add_prio(out, &count, l, n, 3);
    if (count == 0) add(out, &count, "127.0.0.1");
    return count;
}
