#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bounded gossiped endpoints learned from TLS-verified `hello` exchanges.
 * Untrusted hints are never displayed until a direct mutual-TLS `hello` succeeds. */

#define TR_NEARBY_MESH_HINTS_MAX 64
#define TR_NEARBY_MESH_TTL_MS (5 * 60 * 1000)
#define TR_NEARBY_MESH_MISSES_MAX 2

typedef struct {
    uint32_t addr;     /* IPv4 in network byte order */
    uint16_t port;     /* 0: empty slot */
    bool tailnet;      /* true: 100.64.0.0/10, false: local LAN */
    int64_t seen_ms;   /* last gossiped time (steady clock) */
    int64_t asked_ms;  /* last probe attempt time (steady clock) */
    uint8_t misses;
} tr_nearby_mesh_hint_t;

#ifdef TR_NEARBY_INTERNAL
typedef struct tr_nearby tr_nearby_t;

/* Populates `hello->ips` (local non-loopback + tailnet) and `hello->peers` (verified online peers). */
void tr_nearby_mesh_fill_hello(tr_nearby_t *n, const char *exclude_id, tr_nearby_hello_t *hello);

/* Records validated LAN/Tailscale endpoints from a received `hello`. */
void tr_nearby_mesh_ingest(tr_nearby_t *n, uint32_t sender_addr, uint16_t sender_port,
                           const tr_nearby_hello_t *hello);

/* Selects the next due unexpired Tailscale hint not already listed or in flight; caller holds `n->mu`. */
bool tr_nearby_mesh_next_tailnet_locked(const tr_nearby_t *n, int64_t now_ms, int64_t retry_ms,
                                        uint32_t *addr, uint16_t *port, int64_t *due_ms);

/* Records a probe attempt or miss for a Tailscale hint; caller holds `n->mu`. */
void tr_nearby_mesh_note_tailnet_locked(tr_nearby_t *n, uint32_t addr, uint16_t port, int64_t now_ms);
void tr_nearby_mesh_miss_locked(tr_nearby_t *n, uint32_t addr, uint16_t port, int64_t asked_ms);

/* Records a TLS-verified LAN peer discovered or refreshed via unicast mesh `hello`. */
void tr_nearby_heard_lan(tr_nearby_t *n, const char *id, const tr_nearby_hello_t *hello,
                         uint32_t addr, uint16_t port);

/* A beacon or the search found something that listens there on the own network: ask it now,
 * unless it was asked in the last 10 s. */
void tr_nearby_mesh_hint(tr_nearby_t *n, uint32_t addr, uint16_t port);

/* An address out of a code (R13): asked like a heard one. Only an own network or Tailscale. */
void tr_nearby_mesh_invite(tr_nearby_t *n, uint32_t addr, uint16_t port);

/* A hello to `id` inside a `reach` stream passed on by `through`: true when it proved its key. */
bool tr_nearby_mesh_hello_reach(tr_nearby_t *n, const char *through, const char *id, tr_nearby_hello_t *peer);

/* Probes up to 8 due LAN mesh hints or mDNS LAN peers for gossip exchange. True while a hint
 * is still due. */
bool tr_nearby_mesh_tick_lan(tr_nearby_t *n);

/* Shared helpers for anonymous/open probing across Tailscale and LAN mesh. */
SSL_CTX *tr_nearby_throwaway_context(const tr_nearby_identity_t *own);
uint16_t tr_nearby_open_port(tr_nearby_t *n);
#endif
