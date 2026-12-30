#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Route kinds in B6 priority order: LAN -> DIRECT -> TAILNET -> REACH -> BLUETOOTH. */
typedef enum {
    TR_NEARBY_LAN = 0,
    TR_NEARBY_DIRECT = 1,
    TR_NEARBY_TAILNET = 2,
    TR_NEARBY_REACH = 3, /* inside a `reach` channel; present when seen_ms != 0 */
    TR_NEARBY_BLUETOOTH = 4,
    TR_NEARBY_ROUTES = 5,
} tr_nearby_route_kind_t;

/* Bluetooth L2CAP endpoint; psm == 0 means absent. */
typedef struct {
    uint8_t bdaddr[6];
    uint8_t addr_type;
    uint16_t psm;
} tr_nearby_bt_addr_t;

/* One way to reach a device. */
typedef struct {
    char ip[46];
    uint16_t port;          /* 0: absent for IP routes */
    tr_nearby_bt_addr_t bt; /* psm == 0: absent for Bluetooth route */
    char via[33];           /* REACH only: who passes on, or empty */
    int64_t seen_ms;        /* last known to work; Tailscale: a tr_nearby_tailnet_ms() time */
    int64_t asked_ms;       /* Tailscale only: when a hello was last sent there */
    int misses;             /* Tailscale only: hellos in a row without an answer */
    bool doubted;           /* Tailscale only: the device answered elsewhere since `asked_ms` */
    bool given;             /* REACH only: waiting for tr_reach_link()'s channel */
} tr_nearby_route_t;

static inline const char *tr_nearby_route_name(int kind) {
    switch (kind) {
    case TR_NEARBY_LAN:
        return "lan";
    case TR_NEARBY_DIRECT:
        return "direct";
    case TR_NEARBY_TAILNET:
        return "tailnet";
    case TR_NEARBY_REACH:
        return "reach";
    case TR_NEARBY_BLUETOOTH:
        return "bluetooth";
    default:
        return "unknown";
    }
}

static inline bool tr_nearby_route_present(const tr_nearby_route_t *r, int kind) {
    if (!r || kind < 0 || kind >= TR_NEARBY_ROUTES) return false;
    if (kind == TR_NEARBY_REACH) return r->seen_ms != 0;
    return kind == TR_NEARBY_BLUETOOTH ? r->bt.psm != 0 : r->port != 0;
}

static inline bool tr_nearby_routes_bt_only(const tr_nearby_route_t routes[TR_NEARBY_ROUTES]) {
    if (!routes || !tr_nearby_route_present(&routes[TR_NEARBY_BLUETOOTH], TR_NEARBY_BLUETOOTH)) return false;
    for (int k = 0; k < TR_NEARBY_BLUETOOTH; ++k) {
        if (tr_nearby_route_present(&routes[k], k)) return false;
    }
    return true;
}

typedef struct {
    int kind;
    char ip[46];
    uint16_t port;
    char via[33];
    char through[64];
    int64_t seen_ms;
} tr_nearby_way_t;

typedef struct tr_nearby tr_nearby_t;
size_t tr_nearby_ways(tr_nearby_t *n, const char *id, tr_nearby_way_t out[TR_NEARBY_ROUTES]);
