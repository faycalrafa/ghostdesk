#pragma once

#include "services/gd_cast_source.h"

/* The temporary server of one cast (icm/docs/nearby-services.md, C9). It serves only a
 * receiver's token, from that receiver's address. */

#define GD_CAST_RECEIVERS 5
#define GD_CAST_REQUESTS 4 /* at once, per receiver */
#define GD_CAST_TOKEN_LEN 64
#define GD_CAST_STATE_MAX 1024

typedef struct gd_cast_http gd_cast_http_t;

/* Called on the server's threads. */
typedef struct {
    /* The player: name is "" for the page, else cast.css, cast.js, ghost.js, ghost.css or
     * hls.light.min.js. */
    bool (*asset)(void *user, const char *name, const void **data, size_t *len);
    /* Writes the JSON of the clock, returns its length. */
    size_t (*clock)(void *user, unsigned receiver, char *json, size_t cap);
    void (*state)(void *user, unsigned receiver, const char *body, size_t len);
    void *user;
} gd_cast_http_ops_t;

/* Serves `source` on a free port; takes its own reference. `cache` must outlive the server. */
gd_cast_http_t *gd_cast_http_new(gd_cast_cache_t *cache, gd_cast_source_t *source, const gd_cast_http_ops_t *ops);
void gd_cast_http_free(gd_cast_http_t *h);
uint16_t gd_cast_http_port(const gd_cast_http_t *h);

/* A receiver at `addr` (IPv4, network byte order) with a fresh token. False for a sixth. */
bool gd_cast_http_add(gd_cast_http_t *h, uint32_t addr, char token[GD_CAST_TOKEN_LEN + 1], unsigned *receiver);
/* Gives a receiver added with address 0, which nobody has, the address it is served from. */
bool gd_cast_http_bind(gd_cast_http_t *h, unsigned receiver, uint32_t addr);
void gd_cast_http_remove(gd_cast_http_t *h, unsigned receiver);
/* NULL, "connection" or "drm". */
const char *gd_cast_http_reason(gd_cast_http_t *h);
