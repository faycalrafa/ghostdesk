#pragma once

/* The search of the own network (contract R1), and what was heard on each network. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef TR_NEARBY_TEST_HOOKS
/* How discovery behaves. `loopback`: it looks at 127.0.0.1 alone, whatever networks there are.
 * `scan_port`: where the search knocks. Only while no instance runs. */
void tr_nearby_test_discovery(bool loopback, bool mdns, bool beacon, uint16_t scan_port);
#endif

#include "tr_json.h"

typedef struct tr_nearby tr_nearby_t;

/* A search by hand: the beacons, every network and Tailscale. */
void tr_nearby_scan_now(tr_nearby_t *n);
/* The member "search" of GET /api/nearby. */
void tr_nearby_search_json(tr_nearby_t *n, tr_jb_t *jb);

#ifdef TR_NEARBY_INTERNAL
#include "mdns/tr_mdns_browse.h"
#include "tr_nearby_guard.h"

#include <net/if.h>

#define TR_NEARBY_SEARCH_NETS 8
#define TR_NEARBY_OUTER_MAX 2

typedef enum { TR_NEARBY_BY_BEACON, TR_NEARBY_BY_MDNS, TR_NEARBY_BY_SEARCH, TR_NEARBY_BY_COUNT } tr_nearby_by_t;

typedef struct {
    bool present;
    uint32_t net; /* the /24 around the own address, network byte order; 0: never used */
    char interface[IF_NAMESIZE];
    uint8_t heard[TR_NEARBY_BY_COUNT][32]; /* one bit for each last byte of an address */
    int64_t scanned_ms;                    /* 0: never */
} tr_nearby_searched_t;

/* Guarded by the engine's lock */
struct tr_nearby_search {
    tr_nearby_searched_t nets[TR_NEARBY_SEARCH_NETS];
    bool now;      /* a search by hand waits */
    bool scanning; /* a worker runs */
    tr_nearby_net_t outer[TR_NEARBY_OUTER_MAX]; /* behind the router */
    size_t outer_count;
    bool tracing; /* a worker looks for them */
};

/* `addr` answered or spoke; with the lock held. */
void tr_nearby_search_count_locked(tr_nearby_t *n, uint32_t addr, tr_nearby_by_t by);
/* Knocks on `port` at every other address of the /24 around `addr` and hints at those that
 * open. Blocks a few seconds; returns how many opened. */
size_t tr_nearby_scan_net(tr_nearby_t *n, uint32_t addr, uint32_t mask, uint16_t port);
/* May a browser of the network `addr`/`mask` believe an announcement from `ip`? */
bool tr_nearby_discovery_wants(uint32_t addr, uint32_t mask, const char *ip);
/* Checks one listed device that was not heard for a while. False when there was none to check. */
bool tr_nearby_check_silent(tr_nearby_t *n);
#endif
