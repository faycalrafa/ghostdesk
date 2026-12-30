#pragma once

#include "gd_services.h"

/* The one list of transfers (R27): files of the chat, `Send files` and shared folders, running and past.
 * The services that move the bytes put theirs in; what the page asks for goes back to them. Kept in
 * transfers.json on this device alone. Safe from any thread; its lock is taken last. */

#define GD_TRANSFER_LOG_MAX 200

typedef struct gd_transfer_log gd_transfer_log_t;

/* NULL strings count as empty. */
typedef struct gd_transfer {
    const char *id;    /* at most 48 bytes */
    const char *kind;  /* "chat", "send" or "folder" */
    bool out;
    const char *peer;  /* a device id */
    const char *name;  /* the first file */
    size_t count;
    uint64_t size, done;
    double speed;
    const char *state; /* "running", "waiting", "paused", "done", "failed" or "cancelled" */
    const char *by;    /* "me" or "them": who paused */
    const char *why;
    const char *where; /* the first file here, an absolute path */
    const char *ref;   /* what its service needs to begin again; never shown */
} gd_transfer_t;

/* "pause", "resume", "cancel" or "again"; the HTTP status, with a sentence in `err`. Without a lock. */
typedef int (*gd_transfer_act_fn)(void *user, const char *what, const gd_transfer_t *t, char *err, size_t cap);

gd_transfer_log_t *gd_transfer_log_new(gd_services_t *s, tr_nearby_trust_t *trust);
/* Before the first transfer of this kind; "send" is served by the log itself. */
void gd_transfer_log_handler(gd_transfer_log_t *t, const char *kind, gd_transfer_act_fn fn, void *user);
/* Adds or replaces the entry with this id. An empty `where` or `ref` keeps the one there. */
void gd_transfer_log_put(gd_transfer_log_t *t, const gd_transfer_t *e);
/* A transfer of the nearby engine changed. Tells the page. */
void gd_transfer_log_nearby(gd_transfer_log_t *t, const tr_nearby_transfer_t *n);
bool gd_transfer_log_where(gd_transfer_log_t *t, const char *id, char out[1024]);
