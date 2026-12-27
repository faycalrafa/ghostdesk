#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Who may ask, and how often. Addresses are IPv4 in network byte order, as in
 * `s_addr`. Times come from the caller, in milliseconds of one steady clock. */

#define TR_NEARBY_GUARD_SLOTS 64
#define TR_NEARBY_GUARD_STRIKES 3
#define TR_NEARBY_BT_GLOBAL_STRIKES 10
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
    int64_t bt_strikes[TR_NEARBY_BT_GLOBAL_STRIKES - 1]; /* oldest first */
    int bt_strike_count;
    int64_t bt_blocked_until;
} tr_nearby_guard_t;

/* Guard key in reserved 240.0.0.0/4 (network byte order) for a Bluetooth address. */
uint32_t tr_nearby_bt_key(const uint8_t bdaddr[6]);
/* True for keys produced by tr_nearby_bt_key(). */
bool tr_nearby_key_is_bluetooth(uint32_t key);

/* Guard key in 0.0.0.0/8 (network byte order, never 0) for a device that came through `reach`:
 * strikes count for the device, never for an address. */
uint32_t tr_nearby_reach_key(const char *id);
bool tr_nearby_key_is_reach(uint32_t key);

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

typedef struct tr_nearby tr_nearby_t;

/* The networks that may be dialled: the own ones and those behind the router (R2). */
size_t tr_nearby_dial_nets(tr_nearby_t *n, tr_nearby_net_t *out, size_t cap);
/* May we connect to `addr`? Says nothing about who may connect to us. */
bool tr_nearby_dial_allowed(tr_nearby_t *n, uint32_t addr);
/* Is `addr` in a network behind the router? */
bool tr_nearby_in_outer(tr_nearby_t *n, uint32_t addr);
#ifdef TR_NEARBY_TEST_HOOKS
/* One more network behind the router, for every instance. Only while no instance runs. */
void tr_nearby_test_outer(uint32_t addr, uint32_t mask);
#endif

#define TR_NEARBY_TAILNET_PEERS_MAX 64

/* The Tailscale network this computer is on. */
typedef struct {
    uint32_t own; /* 0: none */
    struct {
        uint32_t addr;
        bool is_phone;
    } peers[TR_NEARBY_TAILNET_PEERS_MAX];
    size_t count;
} tr_nearby_tailnet_t;

/* Is `addr` one that Tailscale hands out (100.64/10)? Proves nothing by itself. */
bool tr_nearby_in_tailnet_range(uint32_t addr);

/* Did a connection from `peer` that arrived at our address `local` come through
 * Tailscale? `own` is this computer's address there, 0 when unknown. */
bool tr_nearby_is_tailnet(uint32_t peer, uint32_t local, uint32_t own);

/* Did this accepted connection arrive through the interface that holds the address `own`? A
 * neighbour on Wi-Fi can send packets to our Tailscale address too. False when unknown. */
bool tr_nearby_arrived_where(int fd, uint32_t own);

#ifdef TR_NEARBY_TEST_HOOKS
/* Another range than 100.64/10. Only while no instance runs. */
void tr_nearby_test_tailnet_range(uint32_t net, uint32_t mask);
#endif

/* Records a request that `addr` made and nobody accepted. */
void tr_nearby_guard_strike(tr_nearby_guard_t *g, uint32_t addr, int64_t now_ms);

/* True for ten minutes after the third strike within ten minutes. */
bool tr_nearby_guard_blocked(const tr_nearby_guard_t *g, uint32_t addr, int64_t now_ms);

/* Global stranger bucket for Bluetooth peers (phones rotate BLE addresses). */
void tr_nearby_guard_bt_strike(tr_nearby_guard_t *g, int64_t now_ms);
/* True for ten minutes after the tenth unpaired Bluetooth strike within ten minutes. */
bool tr_nearby_guard_bt_blocked(const tr_nearby_guard_t *g, int64_t now_ms);

/* A pause for everybody, whatever their address: a stranger on the network can have many. */
#define TR_NEARBY_PAUSE_TRIES 5

/* Zero-initialised is ready to use. Not locked: the owner does that. */
typedef struct {
    int64_t failed[TR_NEARBY_PAUSE_TRIES]; /* within the window, oldest first */
    int failed_count;
    int running;
    int64_t until;  /* end of the last pause */
    int64_t length; /* of that one; 0: there was none */
} tr_nearby_pause_t;

#define TR_NEARBY_PAUSE_LONGEST_MS (24 * 60 * 60 * 1000)

/* An attempt starts. False, and then nothing to end, during a pause, or when the attempts still running could exceed that. */
bool tr_nearby_pause_begin(tr_nearby_pause_t *p, int64_t now_ms);
/* True when this failure, the fifth within ten minutes, starts a pause. That lasts ten minutes,
 * or twice as long as one that ended less than a day ago, but at most `longest_ms`. */
bool tr_nearby_pause_end(tr_nearby_pause_t *p, bool failed, int64_t now_ms, int64_t longest_ms);
/* Forgets every failure and pause. Attempts that run go on. */
void tr_nearby_pause_forget(tr_nearby_pause_t *p);

/* Address of the interface that reaches the local network; empty when offline.
 * `cap` must hold an IPv4 address as text. */
void tr_nearby_local_address(char *out, size_t cap);
