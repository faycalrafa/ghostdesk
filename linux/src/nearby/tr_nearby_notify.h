#pragma once

#include "tr_nearby.h"

#include <stdbool.h>

/* Desktop notifications for transfers and pairing, through notify-send. Without it, or
 * without a notification service, requests wait for the panel or a command. */

typedef struct tr_nearby_notify tr_nearby_notify_t;

/* What the buttons do. Called on a thread of this module, with an id that may be out of date. */
typedef struct {
    void (*answer)(void *user, const char *transfer_id, bool accept);
    void (*cancel)(void *user, const char *transfer_id);
    void (*pair_answer)(void *user, const char *pairing_id, bool match);
    /* True when that device can pair again with the passkey. */
    bool (*unpair)(void *user, const char *device_id);
    void *user;
} tr_nearby_notify_actions_t;

/* `downloads` is opened on request. NULL when no thread can be started. The other functions
 * accept NULL. */
tr_nearby_notify_t *tr_nearby_notify_start(const char *downloads, const tr_nearby_notify_actions_t *actions);
/* Ends every notify-send; no thread and no call of an action is left afterwards. */
void tr_nearby_notify_stop(tr_nearby_notify_t *n);
/* These take a copy and return at once. */
void tr_nearby_notify_change(tr_nearby_notify_t *n, const tr_nearby_transfer_t *t);
void tr_nearby_notify_pairing(tr_nearby_notify_t *n, const tr_nearby_pairing_t *p);

/* Wrong passkeys pause pairing by passkey. */
void tr_nearby_notify_pause(tr_nearby_notify_t *n);

#ifdef TR_NEARBY_NOTIFY_INTERNAL
/* Shared by tr_nearby_notify.c and tr_nearby_notify_pair.c only. */

#include "tr_nearby_text.h"

#include <pthread.h>
#include <stdatomic.h>

/* Room for transfers that ended while their last notice still offers a button. */
#define TR_NOTIFY_SLOTS (TR_NEARBY_TRANSFERS_MAX * 2)
#define TR_NOTIFY_QUICK_MS 2000
#define TR_NOTIFY_PROMPT_MS 60000
#define TR_NOTIFY_OPEN_MS (10 * 60 * 1000)
#define TR_NOTIFY_NAME_CAP (TR_NEARBY_DISPLAY_CAP * 5)
#define TR_NOTIFY_BODY_CAP (TR_NOTIFY_NAME_CAP * 2 + 160)

typedef union {
    tr_nearby_transfer_t transfer;
    tr_nearby_pairing_t pairing;
} tr_notify_subject_t;

/* The notices of one transfer or pairing, which replace each other */
typedef struct {
    tr_nearby_notify_t *owner;
    bool used;
    bool dirty; /* `latest` was not shown yet */
    bool busy;  /* being shown: the fields from `shown` on belong to that thread */
    bool pairing; /* which of the two the subjects are */
    bool direct;  /* files that nobody was asked about: they can be cancelled */
    tr_notify_subject_t latest;
    int64_t next_progress_ms;
    atomic_bool answered; /* ends the notice that waits for a click */

    tr_notify_subject_t shown;
    char notice[16]; /* id of the notification on screen, empty when none */
    bool quiet;      /* no more notices, except how a transfer ended */
    bool asked;      /* the owner was asked to compare the number */
} tr_notify_slot_t;

struct tr_nearby_notify {
    char downloads[4096];
    tr_nearby_notify_actions_t actions;
    pthread_t worker;
    atomic_bool stop;
    pthread_mutex_t mu; /* guards the slots, apart from what is said above */
    pthread_cond_t cond;
    size_t busy;
    tr_notify_slot_t slots[TR_NOTIFY_SLOTS];
};

typedef enum { TR_NOTIFY_OK, TR_NOTIFY_REJECTED, TR_NOTIFY_ENDED } tr_notify_result_t;

/* Runs notify-send with the options in `extra`. `summary` and `body` hold no markup but what
 * tr_nearby_escape() made. `out` receives the id or button it prints. ENDED: by `stop`, by
 * the time, or it could not run. */
tr_notify_result_t tr_notify_send(const atomic_bool *stop, int timeout_ms, const char *const *extra,
                                  const char *summary, const char *body, char out[16]);
/* Shows a new notification and keeps its id; false when that is not possible. */
bool tr_notify_new(tr_notify_slot_t *s, const atomic_bool *stop, const char *option, const char *value,
                   const char *summary, const char *body);
/* A question with two buttons, put on screen for a minute. Receives the button, or "". */
void tr_notify_ask(tr_notify_slot_t *s, const char *yes, const char *no, const char *summary,
                   const char *body, char out[16]);
/* Replaces the notice on screen, or shows a new one. With a button, waits for it. */
void tr_notify_end(tr_notify_slot_t *s, const char *button, const char *summary, const char *body,
                   char out[16]);
/* A name from another device, ready for a notification */
void tr_notify_name(const char *name, char out[TR_NOTIFY_NAME_CAP]);

/* The slot with this id, or a new one; NULL when all are taken. With the lock held. */
tr_notify_slot_t *tr_notify_slot_locked(tr_nearby_notify_t *n, bool pairing, const char *id);
/* tr_nearby_notify_pair.c: shows what `s->shown.pairing` says. */
void tr_notify_show_pairing(tr_notify_slot_t *s);
#endif
