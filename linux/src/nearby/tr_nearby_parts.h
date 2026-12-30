#pragma once

#include "tr_nearby_wire.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* What this device has of the transfers with a `tid` that others send to it (R27). Kept on disk, so
 * that they go on after a cut or a restart. Safe from any thread. */

#define TR_NEARBY_PARTS_MAX 64
#define TR_NEARBY_PARTS_KEEP_MS (7LL * 24 * 60 * 60 * 1000)

typedef struct {
    char tid[17], id[17]; /* `id`: of the transfer in the list */
    char peer[33], peer_name[64], peer_type[8];
    char first[256], where[1024]; /* the first file, and where it was saved */
    size_t count, file;           /* files before `file` are complete */
    uint64_t total, before, at;   /* `before`: bytes of the complete ones; `at`: of `file` */
    char location[1024];          /* the part of `file`, or "" */
    char by[8];                   /* "", "me": paused here, "gone": cancelled here */
} tr_nearby_part_info_t;

typedef struct tr_nearby_parts tr_nearby_parts_t;

typedef enum { TR_NEARBY_PART_NEW, TR_NEARBY_PART_GO_ON, TR_NEARBY_PART_NO } tr_nearby_part_verdict_t;

/* `path` NULL: in memory only. A damaged file counts as empty. */
tr_nearby_parts_t *tr_nearby_parts_open(const char *path);
void tr_nearby_parts_close(tr_nearby_parts_t *p);

/* An offer arrived. GO_ON: it is known, `out` says from where, and it is taken until _end(). NO: `why` is
 * the reason: another peer or list, paused, cancelled, or under way already. */
tr_nearby_part_verdict_t tr_nearby_parts_offer(tr_nearby_parts_t *p, const char *peer, const tr_nearby_offer_t *offer,
                                               tr_nearby_part_info_t *out, const char **why);
/* A new one was accepted; it is taken until _end(). False when there is no room, or it is known. */
bool tr_nearby_parts_begin(tr_nearby_parts_t *p, const char *id, const char *peer, const char *peer_name,
                           const tr_nearby_offer_t *offer);
/* From now on `file` is being written to `location` ("": not begun). `where`: the file before it, or NULL. */
void tr_nearby_parts_at(tr_nearby_parts_t *p, const char *tid, size_t file, const char *location, const char *where);
/* The connection ended. `keep`: it may go on; else the part is forgotten, and with it the question. */
void tr_nearby_parts_end(tr_nearby_parts_t *p, const char *tid, bool keep);
/* "me", "gone" or "" for a transfer that is not complete, by its id or tid; `out` is what it was. A part that
 * is not taken is removed with "gone". */
bool tr_nearby_parts_mark(tr_nearby_parts_t *p, const char *id, const char *by, tr_nearby_part_info_t *out);
void tr_nearby_parts_by(tr_nearby_parts_t *p, const char *tid, char out[8]);
/* Those that may go on, for the list after a start. */
size_t tr_nearby_parts_list(tr_nearby_parts_t *p, tr_nearby_part_info_t *out, size_t cap);
