#pragma once

#include "services/gd_cast_cache.h"
#include "services/gd_cast_net.h"

/* One thing that is cast, or one part of a playlist: a local file or an http(s) address.
 * Addresses are checked where they are connected to (icm/docs/nearby-services.md, C9):
 * loopback and link-local never, a private one only for a private link of the owner. */

typedef struct gd_cast_source gd_cast_source_t;

#define GD_CAST_PLAYLIST_MAX (4u << 20)
#define GD_CAST_NOT_INSTALLED "This is a web page, not a video. Install yt-dlp to cast from it."

/* What the owner named: a path or an address, through yt-dlp when it is a web page. NULL with
 * a sentence in `err` and, in `reason`, "connection", "drm" or "unavailable". */
gd_cast_source_t *gd_cast_source_open(gd_cast_cache_t *cache, const char *what, const atomic_bool *stop,
                                      const char **reason, char *err, size_t err_cap);
/* The same for a file that is open already, typed by `name`. It owns `fd` in every case. */
gd_cast_source_t *gd_cast_source_open_fd(gd_cast_cache_t *cache, int fd, const char *name);
/* A part a playlist named. `allow_private` comes from gd_cast_source_private() of the playlist. */
gd_cast_source_t *gd_cast_source_open_part(gd_cast_cache_t *cache, const char *url, bool allow_private,
                                           const atomic_bool *stop);
gd_cast_source_t *gd_cast_source_ref(gd_cast_source_t *s);
void gd_cast_source_unref(gd_cast_source_t *s);

uint64_t gd_cast_source_id(const gd_cast_source_t *s);
int64_t gd_cast_source_size(const gd_cast_source_t *s); /* -1 while unknown */
const char *gd_cast_source_type(const gd_cast_source_t *s); /* from a fixed table */
bool gd_cast_source_playlist(const gd_cast_source_t *s);
bool gd_cast_source_spooled(const gd_cast_source_t *s); /* a server without ranges */
/* Whether `offset` can be asked for now: without ranges only what has arrived. */
bool gd_cast_source_reaches(const gd_cast_source_t *s, uint64_t offset);
/* NULL, or why the source ended: "connection". */
const char *gd_cast_source_reason(const gd_cast_source_t *s);

/* The whole text of a playlist, fetched anew; NULL on failure. `base` (GD_CAST_URL_MAX) and
 * `allow_private` are what its addresses are resolved and checked with. */
char *gd_cast_source_text(gd_cast_source_t *s, const atomic_bool *stop, size_t *len, char *base,
                          bool *allow_private);

/* For the cache. direct: true when the source needs no blocks (file, no ranges). */
bool gd_cast_source_direct(gd_cast_source_t *s, uint64_t offset, void *buf, size_t len, const atomic_bool *stop,
                           ssize_t *out);
bool gd_cast_source_fetch(gd_cast_source_t *s, uint64_t offset, size_t len, void *buf, const atomic_bool *stop);
