#pragma once

/* Shared by gd_chat.c (threads and channels) and gd_chat_page.c (what the hub page sees and does). */

#include "gd_chat.h"
#include "gd_chat_store.h"
#include "nearby/tr_nearby_notify.h"

#include <limits.h>
#include <pthread.h>
#include <time.h>

#define PEERS_MAX 256       /* remembered as accepted or blocked */
#define NOTICE_POINTS 120
#define OPEN_MESSAGES 100

typedef struct {
    char id[PEERS_MAX][GD_CHAT_ID_LEN + 1];
    size_t count;
} ids_t;

typedef struct {
    gd_chat_log_t log;
    char name[64]; /* as last seen: plain text from the other device */
    bool listed;   /* was in the device list when last looked */
    int64_t noticed_ms;
} thread_t;

struct gd_chat {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    tr_nearby_notify_t *notify;
    char dir[PATH_MAX];

    pthread_mutex_t mu; /* guards what follows; never held around gd_services_changed() */
    thread_t **threads;
    size_t count;
    ids_t accepted, blocked;
    uint64_t clock; /* the last number given to a message */
    tr_nearby_channel_t *channels[TR_NEARBY_CHANNELS_MAX];
    char pending[TR_NEARBY_CHANNELS_MAX][GD_CHAT_ID_LEN + 1]; /* asked for, not yet answered */
    char open[GD_CHAT_ID_LEN + 1]; /* the thread the page shows */
    int64_t looked_ms;             /* when the page last asked for the state */
};

int64_t gd_chat_clock_ms(clockid_t id);
/* All that follows: with the lock held. */
bool gd_chat_has(const ids_t *l, const char *id);
void gd_chat_forget(ids_t *l, const char *id);
thread_t *gd_chat_find(const gd_chat_t *c, const char *id);
/* The thread of this device, made when there is none; NULL on no memory. */
thread_t *gd_chat_thread_of(gd_chat_t *c, const char *id);
/* Writes chat.json. */
bool gd_chat_save(const gd_chat_t *c);
/* The thread's name, or else what the lists call the device; "" when nobody knows it. */
bool gd_chat_known(gd_chat_t *c, const char *id, char name[64], bool *listed);
/* Sends what waits, over the open channel or else by asking for one, once. */
void gd_chat_deliver(gd_chat_t *c, const thread_t *t);

/* gd_chat_page.c: the service's part of the hub state, and its actions; these lock. */
void gd_chat_state(void *self, tr_jb_t *jb);
int gd_chat_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
