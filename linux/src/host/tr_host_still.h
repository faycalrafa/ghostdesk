#pragma once

#include <stddef.h>
#include <stdint.h>

struct tr_host;

/* Takes one picture of the primary display, without the cursor, as a PNG that the caller wipes and
 * frees. Returns NULL, or why not (icm/docs/nearby-services.md, C10): "unavailable" (locked, screen
 * off, or no way to take it), "permission" (the desktop has not given it before; it is never asked
 * from here) or "full" (another picture is being taken). Blocks for some seconds; never call it on
 * a channel's thread. */
const char *tr_host_still(struct tr_host *host, uint8_t **png, size_t *len, uint32_t *width, uint32_t *height);
