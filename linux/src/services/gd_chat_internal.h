#pragma once

/* Shared by gd_chat.c (contacts and channels), gd_chat_deliver.c (what goes over them) and
 * gd_chat_page.c (what the hub page sees and does). */

#include "gd_chat.h"
#include "gd_chat_contacts.h"
#include "nearby/tr_nearby_notify.h"

#include <pthread.h>
#include <time.h>

#define NOTICE_POINTS 120
#define OPEN_MESSAGES 100
#define SEEN_MAX 200 /* ids in one `seen` */
#define ASKED_MAX TR_NEARBY_PROMPTS_MAX

typedef struct {
    gd_chat_log_t log; /* log.device is the contact id */
    int64_t noticed_ms;
} thread_t;

/* An open channel and what the other side showed when it was opened. */
typedef struct {
    tr_nearby_channel_t *ch;
    char contact[GD_CHAT_ID_LEN + 1];
    bool v2;
} link_t;

struct gd_chat {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    tr_nearby_notify_t *notify;
    char dir[PATH_MAX - 64];

    pthread_mutex_t mu; /* guards what follows; never held around gd_services_changed() */
    gd_contacts_t *contacts;
    thread_t **threads;
    size_t count;
    link_t links[TR_NEARBY_CHANNELS_MAX];
    char pending[TR_NEARBY_CHANNELS_MAX][GD_CHAT_ID_LEN + 1]; /* devices asked, not yet answered */
    char listed[TR_NEARBY_DEVICES_MAX][GD_CHAT_ID_LEN + 1];   /* the devices when last looked */
    size_t listed_count;
    char open[GD_CHAT_ID_LEN + 1]; /* what the page shows: a contact or device id */
    int64_t looked_ms;             /* when the page last asked for the state */
    struct {                       /* cards of strangers who wait for the owner, for "Block" */
        char device[GD_CHAT_ID_LEN + 1];
        tr_card_t card;
    } asked[ASKED_MAX];
    size_t asked_next;
};

int64_t gd_chat_clock_ms(clockid_t id);
/* All that follows: with the lock held. */

/* One of the owner's own devices, this one too. */
bool gd_chat_own(gd_chat_t *c, const char *device_id);
/* The contact a device belongs to, which need not exist yet: the one its history was joined into,
 * else the one whose card alone names it, else its own id. False for an own device. */
bool gd_chat_contact_of(gd_chat_t *c, const char *device_id, char out[GD_CHAT_ID_LEN + 1]);
/* The same for a contact id or a device id, which the page may send. */
bool gd_chat_resolve(gd_chat_t *c, const char *id, char out[GD_CHAT_ID_LEN + 1]);
/* The contact, made and numbered when there is none; NULL when there is no room. */
gd_contact_t *gd_chat_contact(gd_chat_t *c, const char *id);
/* A contact's card takes this one's place; false without memory. */
bool gd_chat_keep_card(gd_chat_t *c, gd_contact_t *k, const tr_card_t *card);
/* The thread of this contact, made when there is none; NULL on no memory. */
thread_t *gd_chat_thread_of(gd_chat_t *c, const char *contact);
thread_t *gd_chat_find(const gd_chat_t *c, const char *contact);
/* Writes contacts.json. */
bool gd_chat_save(const gd_chat_t *c);
/* The card of this person; false without one. */
bool gd_chat_my_card(gd_chat_t *c, tr_card_t *out);

/* {"v":2,"person":card}, which the caller frees; NULL without a person: version 1. */
char *gd_chat_args(gd_chat_t *c);

/* gd_chat_deliver.c */

/* Sends what waits to every device of the contact in reach: over its open channel, or else by
 * asking for one, once. */
void gd_chat_deliver(gd_chat_t *c, const thread_t *t);
/* The oldest message that waits, or else what was read here and not yet told. */
void gd_chat_flush(gd_chat_t *c, const thread_t *t, const link_t *l);
bool gd_chat_waits(const thread_t *t);
void gd_chat_acknowledged(gd_chat_t *c, thread_t *t, const link_t *l, const char *id);
/* A message received; `name` and `notice` get what to show of it, if anything. */
void gd_chat_receive(gd_chat_t *c, const link_t *l, const tr_jv_t *root, char name[64], char **notice);
/* "seen" and "seenok" */
void gd_chat_seen(gd_chat_t *c, thread_t *t, const link_t *l, const tr_jv_t *root, bool answer);

/* gd_chat_page.c: the service's part of the hub state, and its actions; these lock. */
void gd_chat_state(void *self, tr_jb_t *jb);
int gd_chat_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
