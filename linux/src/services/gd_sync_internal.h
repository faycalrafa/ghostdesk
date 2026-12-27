#pragma once

/* Shared by gd_sync.c (channels, and the person first), gd_sync_records.c (the chat's changes and
 * its files) and gd_sync_store.c (what is noted, and the person's messages as JSON). Of the locks
 * here and in the chat never two are held, and none while a packet goes out or anybody is told. */

#include "gd_chat_internal.h"
#include "gd_sync.h"

/* sync.json, beside the histories: up to which number of another device's store all is here. */
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1], epoch[17];
    uint64_t since;
} gd_sync_have_t;

typedef struct {
    char path[PATH_MAX];
    char own[17]; /* the epoch of this store: what is noted says nothing about another one */
    gd_sync_have_t list[TR_NEARBY_PAIRED_MAX];
    size_t count;
} gd_sync_store_t;

/* A file that is missing or damaged counts as nothing noted. */
void gd_sync_store_load(gd_sync_store_t *st, const char *dir, const char *own_epoch);
/* 0 when nothing is known of this epoch. */
uint64_t gd_sync_store_since(const gd_sync_store_t *st, const char *id, const char *epoch);
/* Never back within an epoch. False when it is not on disk. */
bool gd_sync_store_note(gd_sync_store_t *st, const char *id, const char *epoch, uint64_t since);

bool gd_sync_epoch_ok(const char *epoch);
/* The message "person" or "moved"; the caller wipes it. NULL on no memory. */
char *gd_sync_person_json(const char *type, const tr_person_share_t *share, bool secret, size_t *len);
/* Its lists and, when there is one, its secret, which is wiped in `root`. Only the form of the
 * lists is checked: tr_person.c checks what they say. */
bool gd_sync_person_parse(const tr_jv_t *root, tr_person_share_t *out);

typedef enum { WAIT_PERSON, WAIT_SECRET, WAIT_MOVED, READY } step_t;

/* An open channel. */
typedef struct {
    tr_nearby_channel_t *ch; /* NULL: free */
    char device[TR_NEARBY_ID_LEN + 1], epoch[17]; /* the other side's */
    char person[TR_NEARBY_ID_LEN + 1];            /* the key this channel began with */
    char stamp[64];                               /* the card when our lists were sent */
    step_t step;
    bool computer;
    bool moving; /* the key changes by this very channel */
    /* what goes out */
    bool heard, awaiting, dirty;
    uint64_t sent, last; /* what they have; the number of the packet they have not confirmed */
    uint64_t done;       /* the store's number when nothing was left to send */
    uint64_t friends;    /* 1 + the friends' stamp that was sent; 0: nothing yet */
    /* files that come in: only the channel's own thread */
    char (*asked)[65];
    size_t asked_count;
    uint64_t size;
    bool asking;
    gd_media_t *media;
} sync_link_t;

/* An own device, and what of this one it was last offered. */
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1], stamp[64];
    bool here, want, pending;
    int tries;
    uint64_t clock;
} peer_t;

struct gd_sync {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    gd_chat_t *chat;
    char epoch[17];
    pthread_mutex_t mu; /* guards what follows */
    sync_link_t links[TR_NEARBY_CHANNELS_MAX];
    peer_t peers[TR_NEARBY_PAIRED_MAX];
    gd_sync_store_t store;
};

/* ---- gd_sync.c ---- */

/* Paired, and not removed on any device this one has heard of. */
bool gd_sync_allowed(const gd_sync_t *s, const char *device);
/* With the lock. */
sync_link_t *gd_sync_link(gd_sync_t *s, const tr_nearby_channel_t *ch);

/* ---- gd_sync_records.c ---- */

/* Sends the next records, unless some are on their way. From any thread. */
void gd_sync_push(gd_sync_t *s, tr_nearby_channel_t *ch);
/* A packet of a channel whose person step is done, on the channel's own thread. */
void gd_sync_packet(gd_sync_t *s, sync_link_t *l, const char *type, const tr_jv_t *root);
