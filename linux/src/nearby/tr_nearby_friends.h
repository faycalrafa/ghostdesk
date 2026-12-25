#pragma once

#include "tr_nearby_channel.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* People this owner accepted as friends: nearby-friends.json in the settings folder, and the
 * service `friend` that fills it (icm/docs/nearby-services.md, C2). Safe from any thread. A
 * friend may ask; it gets neither files nor control without the owner's yes. */

#define TR_NEARBY_FRIENDS_MAX 64

typedef struct {
    char id[TR_NEARBY_ID_LEN + 1];
    char name[64]; /* chosen by the peer: show as plain text */
    char user[TR_NEARBY_USER_CAP]; /* empty when it has none */
    char type[8];  /* "desktop" or "phone" */
    int64_t since; /* Unix time in seconds */
    bool remote;   /* may control this computer without asking */
} tr_nearby_friend_t;

typedef struct tr_nearby_friends tr_nearby_friends_t;

/* Reads what `dir` holds. A damaged file is set aside with ".damaged" and means no friends.
 * NULL only without memory or with an unusable path. */
tr_nearby_friends_t *tr_nearby_friends_open(const char *dir);
void tr_nearby_friends_close(tr_nearby_friends_t *f);
/* Changes are kept only once on disk: false means nothing changed. Adding a known friend
 * refreshes its name, user and type. False too for a bad id or when the list is full. */
bool tr_nearby_friends_add(tr_nearby_friends_t *f, const tr_nearby_friend_t *who);
bool tr_nearby_friends_remove(tr_nearby_friends_t *f, const char *id);
/* `out` may be NULL. */
bool tr_nearby_friends_find(tr_nearby_friends_t *f, const char *id, tr_nearby_friend_t *out);
/* Returns how many, oldest first. */
size_t tr_nearby_friends_list(tr_nearby_friends_t *f, tr_nearby_friend_t out[TR_NEARBY_FRIENDS_MAX]);
bool tr_nearby_friends_set_remote(tr_nearby_friends_t *f, const char *id, bool remote);

#ifdef TR_NEARBY_INTERNAL
bool tr_nearby_is_friend(tr_nearby_t *n, const char *id);
/* Ends the friendship of every device that is paired or removed. */
void tr_nearby_friends_prune(tr_nearby_t *n);
/* Adds the built-in service `friend`. */
bool tr_nearby_friend_service_add(tr_nearby_t *n);
#endif
