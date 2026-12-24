#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Who may ask, and how often. Addresses are IPv4 in network byte order, as in
 * `s_addr`. Times come from the caller, in milliseconds of one steady clock. */

#define TR_NEARBY_GUARD_SLOTS 64
#define TR_NEARBY_GUARD_STRIKES 3
#define TR_NEARBY_GUARD_WINDOW_MS (10 * 60 * 1000)

typedef struct {
    bool used;
    uint32_t addr;
    int64_t strikes[TR_NEARBY_GUARD_STRIKES - 1]; /* oldest first */
    int strike_count;
    int64_t last_ms;
    int64_t blocked_until;
} tr_nearby_guard_slot_t;

/* Zero-initialised is ready to use. Not locked: the owner does that. */
typedef struct {
    tr_nearby_guard_slot_t slots[TR_NEARBY_GUARD_SLOTS];
} tr_nearby_guard_t;

/* Private, link-local and loopback ranges only. */
bool tr_nearby_ip_allowed(uint32_t addr);

/* One network this computer is on. */
typedef struct {
    uint32_t addr;
    uint32_t mask;
} tr_nearby_net_t;

#define TR_NEARBY_NETS_MAX 32

/* The networks of the Wi-Fi and Ethernet interfaces that are up. VPNs, containers
 * and virtual machines are left out. */
size_t tr_nearby_own_nets(tr_nearby_net_t *out, size_t cap);

/* Is `name` a Wi-Fi or Ethernet interface, or a bridge or bond with one in it?
 * `sysfs` is /sys/class/net. */
bool tr_nearby_is_lan(const char *sysfs, const char *name);

/* May `addr` exchange files with a computer on `nets`? True for loopback, and for
 * an allowed range inside one of them: whoever is behind a router may not. */
bool tr_nearby_peer_allowed(uint32_t addr, const tr_nearby_net_t *nets, size_t count);

/* Records a request that `addr` made and nobody accepted. */
void tr_nearby_guard_strike(tr_nearby_guard_t *g, uint32_t addr, int64_t now_ms);

/* True for ten minutes after the third strike within ten minutes. */
bool tr_nearby_guard_blocked(const tr_nearby_guard_t *g, uint32_t addr, int64_t now_ms);

/* Address of the interface that reaches the local network; empty when offline.
 * `cap` must hold an IPv4 address as text. */
void tr_nearby_local_address(char *out, size_t cap);
