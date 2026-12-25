#pragma once

#include "services/gd_cast_source.h"

/* Playlists for a receiver: every address becomes a number in a table kept here, so a receiver
 * can ask for numbers only. Safe from any thread. */

#define GD_CAST_HLS_ENTRIES 4096

typedef struct gd_cast_hls gd_cast_hls_t;

gd_cast_hls_t *gd_cast_hls_new(gd_cast_cache_t *cache);
void gd_cast_hls_free(gd_cast_hls_t *h);

/* Protected by SAMPLE-AES, Widevine and their like: cannot be cast. */
bool gd_cast_hls_drm(const char *text);
/* `base` and `allow_private` as gd_cast_source_text() gave them; `prefix` goes before each
 * number. NULL when memory or the size limit is reached. */
char *gd_cast_hls_rewrite(gd_cast_hls_t *h, const char *text, const char *base, bool allow_private,
                          const char *prefix, size_t *len);
/* The part behind a number, opened once, to unref. NULL with *known false for a number that
 * is not in the table, with true when it cannot be had. */
gd_cast_source_t *gd_cast_hls_part(gd_cast_hls_t *h, uint64_t n, const atomic_bool *stop, bool *known);
/* How reading a part went. A failed download without ranges is begun again next time. */
void gd_cast_hls_note(gd_cast_hls_t *h, uint64_t n, bool ok);
/* Three failures in a row. */
bool gd_cast_hls_dead(gd_cast_hls_t *h);
