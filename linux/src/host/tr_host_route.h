#pragma once

/* Which of our addresses an answer offers to a viewer, and whether the two share a LAN. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char ip[16];
    uint32_t mask; /* netmask in network byte order */
    int prio;      /* tr_tailscale_iface_priority() */
} gd_route_t;

/* The IPv4 addresses of the interfaces that are up, without loopback. */
size_t gd_route_local(gd_route_t *out, size_t max);

/* The own LAN address in whose subnet `peer` ("a.b.c.d" or "a.b.c.d:port") lies. */
bool gd_route_lan_of(const char *peer, const gd_route_t *l, size_t n, char ip[16]);

/* The addresses to offer, best first. `*lan` is true when the picture can go over a LAN. */
size_t gd_route_pick(const char *caller, const char *tailnet_ip, const char *peer_lan,
                     const gd_route_t *l, size_t n, char out[8][64], bool *lan);
