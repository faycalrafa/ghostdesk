#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/stat.h>

/* What this device sends with `Send files` and has not finished (R27). Kept on disk. An entry that failed
 * for good stays for a week too, so that it can be tried again. Safe from any thread. */

#define TR_NEARBY_OUTBOX_MAX 32
#define TR_NEARBY_OUTBOX_KEEP_MS (7LL * 24 * 60 * 60 * 1000)

typedef struct {
    char *path;
    uint64_t dev, ino, size;
    int64_t mtime, ns;
} tr_nearby_source_t;

typedef struct {
    char tid[17], id[17]; /* `id`: of the transfer in the list */
    char peer[33], peer_name[64], peer_type[8];
    size_t count;
    uint64_t total, done;
    char by[8];   /* "", "me" or "them": who paused */
    char why[16]; /* why it ended, when `over` */
    bool plain;   /* the other device cannot go on: no tid was sent */
    bool over, running;
    int tries;
    int64_t try_ms; /* CLOCK_MONOTONIC */
} tr_nearby_out_t;

typedef struct tr_nearby_outbox tr_nearby_outbox_t;

/* `path` NULL: in memory only. */
tr_nearby_outbox_t *tr_nearby_outbox_open(const char *path);
void tr_nearby_outbox_close(tr_nearby_outbox_t *o);

/* Copies both; it is running from now on. False without room. */
bool tr_nearby_outbox_add(tr_nearby_outbox_t *o, const tr_nearby_out_t *e, const tr_nearby_source_t *files);
/* By id or tid. `files`: owned copies of `out->count` sources, or NULL. */
bool tr_nearby_outbox_get(tr_nearby_outbox_t *o, const char *id, tr_nearby_out_t *out, tr_nearby_source_t **files);
void tr_nearby_sources_free(tr_nearby_source_t *files, size_t count);
/* An attempt ended. `why` NULL: it goes on, later: after 60 s when `by` is "them", else 2 to 60 s.
 * Whoever paused it here meanwhile stays the one who paused. */
void tr_nearby_outbox_ended(tr_nearby_outbox_t *o, const char *tid, uint64_t done, const char *by, const char *why);
void tr_nearby_outbox_plain(tr_nearby_outbox_t *o, const char *tid);
/* `by` "me" pauses; "" goes on, now. False when unknown or over. */
bool tr_nearby_outbox_pause(tr_nearby_outbox_t *o, const char *id, const char *by);
void tr_nearby_outbox_remove(tr_nearby_outbox_t *o, const char *id);
/* The next one that is due for a device `ready` says yes to, marked as running. One for each device. */
bool tr_nearby_outbox_next(tr_nearby_outbox_t *o, bool (*ready)(void *user, const char *peer), void *user,
                           tr_nearby_out_t *out, tr_nearby_source_t **files);
size_t tr_nearby_outbox_list(tr_nearby_outbox_t *o, tr_nearby_out_t *out, size_t cap);
/* The file is still the one that was offered first. */
bool tr_nearby_source_same(const tr_nearby_source_t *s, const struct stat *st);
void tr_nearby_source_take(tr_nearby_source_t *s, const struct stat *st);
