#pragma once

#include "gd_chat_store.h"
#include "nearby/tr_person.h"

#include <limits.h>

/* The people the chat knows: <dir>/contacts.json, beside the histories, and the move to it from
 * version 1. A contact id is a person id, or the device id of a peer without a card. Not safe
 * from several threads at once. */

#define GD_CONTACTS_MAX 256

typedef enum { GD_TALK_ASK, GD_TALK_ON, GD_TALK_OFF } gd_talk_t;

typedef struct {
    char id[GD_CHAT_ID_LEN + 1];
    char name[64];
    bool accepted, blocked;
    int64_t cleared; /* messages with sort <= this are removed */
    gd_talk_t talk;
    tr_card_t *card;                /* NULL: none */
    char to[GD_CHAT_ID_LEN + 1];    /* joined into this one; "" for none */
    uint64_t ver;                   /* of the changes; with dev, the larger wins */
    char dev[GD_CHAT_ID_LEN + 1];   /* who made the last one */
    uint64_t c;                     /* the store's number of the last change */
} gd_contact_t;

typedef struct {
    char dir[PATH_MAX - 64];
    char own[GD_CHAT_ID_LEN + 1];
    char epoch[17];
    uint64_t clock; /* the last number of the store, for contacts and messages */
    gd_contact_t **list; /* each stays where it is until it goes */
    size_t count;
} gd_contacts_t;

/* Reads the contacts of `dir` and numbers every message that has no number. The first time it
 * moves the history of version 1: the folder is copied to <dir>.before-3, the files of the
 * `paired` devices go to <dir>/own, and contacts.json is written last, so that an interrupted
 * move runs again. NULL when that failed; nothing is lost then. */
gd_contacts_t *gd_contacts_open(const char *dir, const char *own_id, const char (*paired)[GD_CHAT_ID_LEN + 1],
                                size_t paired_count);
void gd_contacts_close(gd_contacts_t *cs);
gd_contact_t *gd_contacts_find(const gd_contacts_t *cs, const char *id);
/* The contact, made when there is none; NULL for a bad id or when no other may go. */
gd_contact_t *gd_contacts_get(gd_contacts_t *cs, const char *id);
/* The owner changed it here. */
void gd_contacts_changed(gd_contacts_t *cs, gd_contact_t *contact);
/* A contact record of another own device. False when it is none or there is no room. */
bool gd_contacts_merge(gd_contacts_t *cs, const tr_jv_t *record, bool *changed);
/* The messages of `from` go to `to`; both are saved. A log of either that is in memory must be
 * loaded again. */
bool gd_contacts_join(gd_contacts_t *cs, const char *from, const char *to);
bool gd_contacts_save(const gd_contacts_t *cs);
const char *gd_contacts_epoch(const gd_contacts_t *cs);
uint64_t *gd_contacts_clock(gd_contacts_t *cs); /* for gd_chat_log_load() */
/* The entry as contacts.json holds it, without c when it is a record. */
void gd_contact_json(tr_jb_t *jb, const gd_contact_t *contact, bool record);
