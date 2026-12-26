#pragma once

/* The folder chat/media: small media of the chat, one file per content, named by its SHA-256.
 * Nothing that a message says becomes part of a path but that hash, which is checked first. */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GD_MEDIA_LIMIT (UINT64_C(2) << 30)

typedef struct gd_media gd_media_t;

/* A new file of exactly `size` (1 to GD_CHAT_SMALL) bytes, under a temporary name that nobody
 * else holds. NULL for a bad hash or size, or when it cannot be made. */
gd_media_t *gd_media_begin(const char *dir, const char *sha, uint64_t size);
/* False, and nothing written, for more bytes than were announced. */
bool gd_media_write(gd_media_t *m, const void *data, size_t len);
/* Takes its name only when length and hash are right. `m` is gone either way. */
bool gd_media_finish(gd_media_t *m);
void gd_media_drop(gd_media_t *m);
/* Read only, and noted as used; -1 when it is not here. */
int gd_media_open(const char *dir, const char *sha);
/* Copies a file of 1 to GD_CHAT_SMALL bytes in. */
bool gd_media_add(const char *dir, const char *path, char out_sha[65], uint64_t *out_size);
/* Removes the least recently used until `limit` bytes are left, never one that `keep` wants. */
void gd_media_trim(const char *dir, uint64_t limit, bool (*keep)(const char *sha, void *user), void *user);
/* Removes what an interrupted run left behind; only while nothing writes. */
void gd_media_sweep(const char *dir);
