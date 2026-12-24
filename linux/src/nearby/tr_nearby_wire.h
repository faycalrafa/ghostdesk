#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* JSON messages exchanged between nearby devices. Every parser here takes
 * bytes from strangers: it validates everything and never returns part of a
 * message. */

#define TR_NEARBY_FRAME_MAX 65536u
#define TR_NEARBY_FILES_MAX 256u
#define TR_NEARBY_SIZE_MAX ((UINT64_C(1) << 53) - 1)

typedef struct {
    char name[256];
    uint64_t size;
} tr_nearby_file_t;

typedef struct {
    char name[64];
    char device[8]; /* "desktop" or "phone" */
    tr_nearby_file_t *files;
    size_t count;
    uint64_t total;
} tr_nearby_offer_t;

typedef struct {
    char type[16];   /* "accept", "refuse", "done" or "error" */
    char reason[16]; /* a contract reason; empty when absent or unknown */
    int64_t saved;   /* only for "done" */
} tr_nearby_reply_t;

/* On success the caller owns `out` and calls tr_nearby_offer_free(). On failure
 * `out` is empty. File names are shown as sent, apart from control characters:
 * they may hold path separators and must be cleaned before touching the disk. */
bool tr_nearby_offer_parse(const char *json, size_t len, tr_nearby_offer_t *out);
void tr_nearby_offer_free(tr_nearby_offer_t *offer);

/* Caller frees. NULL when the offer breaks a limit, holds text that is not
 * UTF-8, or does not fit in one frame. `total` is ignored. */
char *tr_nearby_offer_build(const tr_nearby_offer_t *offer);

bool tr_nearby_reply_parse(const char *json, size_t len, tr_nearby_reply_t *out);

/* Caller frees. `reason` is used by "refuse" and "error", `saved` by "done".
 * NULL for an unknown type or reason, or a negative count. */
char *tr_nearby_reply_build(const char *type, const char *reason, int64_t saved);
