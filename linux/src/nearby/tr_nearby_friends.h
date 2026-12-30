#pragma once

#include "tr_nearby_channel.h"
#include "tr_person.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Friends are people (icm/docs/reach.md, R4): the friends and the requests in both directions,
 * nearby-friends.json in the settings folder (version 2), and the service `friend` that fills
 * them. Safe from any thread. A friend may ask; it gets neither files nor control without the
 * owner's yes, or control with the switch `remote`. */

#define TR_NEARBY_FRIENDS_MAX 64
#define TR_NEARBY_REQUESTS_MAX 32 /* of each direction; the oldest gives way */

typedef struct {
    char id[TR_NEARBY_ID_LEN + 1];
    char name[64]; /* chosen by the peer: show as plain text */
    char user[TR_NEARBY_USER_CAP]; /* empty when it has none */
    char type[8];  /* "desktop" or "phone" */
    int64_t since; /* Unix time in seconds; of a request: when it was made */
    bool remote;   /* may control this computer without asking */
    char person[TR_NEARBY_ID_LEN + 1]; /* empty without a card */
    tr_card_t *card; /* NULL: none. Owned by the store; a copy only from the two lists */
    int64_t ver;     /* with `dev`: the larger wins between own devices */
    char dev[TR_NEARBY_ID_LEN + 1];
    bool gone;
    int64_t carded; /* in memory: when the card was last exchanged, in seconds */
} tr_nearby_friend_t;

typedef struct tr_nearby_friends tr_nearby_friends_t;

#define TR_NEARBY_LET_IN_MAX 64
typedef struct {
    size_t count;
    char id[TR_NEARBY_LET_IN_MAX][TR_NEARBY_ID_LEN + 1];
} tr_nearby_let_in_t;

/* TR_NEARBY_ASKED: who asked us. TR_NEARBY_ASKS: whom we asked. */
typedef enum { TR_NEARBY_FRIENDS, TR_NEARBY_ASKED, TR_NEARBY_ASKS } tr_nearby_friend_list_t;

/* What still has to be told to one device: "yes", "no" or "end". */
typedef struct {
    char op[4];
    char id[TR_NEARBY_ID_LEN + 1], person[TR_NEARBY_ID_LEN + 1];
    int64_t at;    /* Unix time in seconds */
    int64_t tried; /* in memory, monotonic milliseconds */
} tr_nearby_tell_t;

#define TR_NEARBY_TELLS_MAX 128

/* Reads what `dir` holds. A damaged file is set aside with ".damaged" and means no friends.
 * NULL only without memory or with an unusable path. */
tr_nearby_friends_t *tr_nearby_friends_open(const char *dir);
void tr_nearby_friends_close(tr_nearby_friends_t *f);
/* This device's id, written as `dev` with every change. */
void tr_nearby_friends_set_own(tr_nearby_friends_t *f, const char *id);
/* Called without a lock after a change of friends or requests. */
void tr_nearby_friends_on_change(tr_nearby_friends_t *f, void (*fn)(void *user), void *user);
/* Grows with every change since the start. */
uint64_t tr_nearby_friends_stamp(tr_nearby_friends_t *f);

/* Changes are kept only once on disk: false means nothing changed. Adding takes the card when
 * there is one and joins the entries of one person, and ends that person's requests. False too
 * for a bad entry or when the list is full. `key`: a device id, also one that only a card
 * names, or a person id. */
bool tr_nearby_friends_add(tr_nearby_friends_t *f, const tr_nearby_friend_t *who);
bool tr_nearby_friends_remove(tr_nearby_friends_t *f, const char *key);
/* `out` may be NULL, and gets no card. */
bool tr_nearby_friends_find(tr_nearby_friends_t *f, const char *key, tr_nearby_friend_t *out);
size_t tr_nearby_friends_count(tr_nearby_friends_t *f);
/* Returns how many, oldest first, without those that are gone. Free with _list_free(). */
size_t tr_nearby_friends_list(tr_nearby_friends_t *f, tr_nearby_friend_t out[TR_NEARBY_FRIENDS_MAX]);
void tr_nearby_friends_list_free(tr_nearby_friend_t *list, size_t count);
bool tr_nearby_friends_set_remote(tr_nearby_friends_t *f, const char *key, bool remote);
/* After any change of friends: ends the control of those let in without asking who may no longer. */
void tr_nearby_friends_control_check(tr_nearby_t *n);
/* The card of an entry of one of the lists. */
bool tr_nearby_friends_card(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, const char *key, tr_card_t *out);

/* The same for requests, of TR_NEARBY_ASKED or TR_NEARBY_ASKS; they end after 30 days. */
bool tr_nearby_friends_request_add(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, const tr_nearby_friend_t *who);
bool tr_nearby_friends_request_end(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, const char *key);
bool tr_nearby_friends_request_find(tr_nearby_friends_t *f, tr_nearby_friend_list_t of, const char *key,
                                    tr_nearby_friend_t *out);
size_t tr_nearby_friends_requests(tr_nearby_friends_t *f, tr_nearby_friend_list_t of,
                                  tr_nearby_friend_t out[TR_NEARBY_REQUESTS_MAX]);

/* What has to be told. A newer one for a device takes the place of the older. */
void tr_nearby_friends_tell(tr_nearby_friends_t *f, const char *op, const char *id, const char *person);
/* Copies those not tried for half a minute at `now_ms`, and marks them tried. */
size_t tr_nearby_friends_due(tr_nearby_friends_t *f, int64_t now_ms, tr_nearby_tell_t *out, size_t cap,
                             bool (*listed)(void *user, const char *id), void *user);
void tr_nearby_friends_told(tr_nearby_friends_t *f, const char *id);
/* True once a day for each friend, so that a device it paired later is learned. */
bool tr_nearby_friends_card_due(tr_nearby_friends_t *f, const char *key);

/* Between own devices: appends records {"r":"f"|"q",...} to the open array from slot `*from` on,
 * until `jb` holds `room` bytes. False when there is nothing left. */
bool tr_nearby_friends_records(tr_nearby_friends_t *f, tr_jb_t *jb, size_t *from, size_t room);
/* Takes the records that are newer. True when something changed. `remote` is never taken. */
bool tr_nearby_friends_merge(tr_nearby_friends_t *f, const tr_jv_t *list);

/* The owner's part; `key` as above. False unless there was something to do, and saved. */
bool tr_nearby_friend_accept(tr_nearby_t *n, const char *key);
bool tr_nearby_friend_refuse(tr_nearby_t *n, const char *key);
bool tr_nearby_friend_cancel(tr_nearby_t *n, const char *key);
/* tr_nearby_friend_ask() with the token of a code that the device shows (R5): friends at once. */
bool tr_nearby_friend_ask_code(tr_nearby_t *n, const char *device_id, const char *token, char out_id[17], char *err,
                               size_t err_cap);
/* Tells listed devices what waits for them, and once a day shows each friend in reach the card. */
void tr_nearby_friends_flush(tr_nearby_t *n);

#ifdef TR_NEARBY_INTERNAL
/* A friend's device, unless it was removed. */
bool tr_nearby_is_friend(tr_nearby_t *n, const char *id);
/* A friend's device that may control this computer without asking. */
bool tr_nearby_lets_control(tr_nearby_t *n, const char *id);
/* Ends the friendship of every person that has a paired device. */
void tr_nearby_friends_prune(tr_nearby_t *n);
/* Adds the built-in service `friend`. */
bool tr_nearby_friend_service_add(tr_nearby_t *n);
#endif

#ifdef TR_NEARBY_FRIENDS_INTERNAL
/* Shared by tr_nearby_friends.c and tr_nearby_friends_file.c only. */
#include <limits.h>
#include <pthread.h>

#define TR_FRIENDS_SLOTS 128 /* of each list, with those that are gone */
#define TR_FRIENDS_REQUEST_AGE (30 * 24 * 3600)

typedef struct {
    size_t count[3];
    tr_nearby_friend_t list[3][TR_FRIENDS_SLOTS];
    size_t tell_count;
    tr_nearby_tell_t tells[TR_NEARBY_TELLS_MAX];
} tr_friends_data_t;

struct tr_nearby_friends {
    pthread_mutex_t mu; /* guards what follows */
    char path[PATH_MAX];
    char own[TR_NEARBY_ID_LEN + 1];
    bool unread; /* a file is there but could not be read or set aside: never replace it */
    bool old;    /* the file is of version 1: keep a copy before the first save */
    uint64_t stamp;
    void (*on_change)(void *user);
    void *user;
    tr_friends_data_t *data;
};

/* With the lock: a deep copy to change, then commit (false: it was dropped) or drop. */
tr_friends_data_t *tr_friends_clone(const tr_friends_data_t *d);
void tr_friends_drop(tr_friends_data_t *d);
bool tr_friends_save(tr_nearby_friends_t *f, const tr_friends_data_t *d);
bool tr_friends_commit(tr_nearby_friends_t *f, tr_friends_data_t *next, bool shared);
/* Unlocks, and tells of the change when `changed`. */
void tr_friends_unlock(tr_nearby_friends_t *f, bool changed);
bool tr_friends_valid(const tr_nearby_friend_t *e);
bool tr_friends_is(const tr_nearby_friend_t *e, const char *key);
bool tr_friends_same(const tr_nearby_friend_t *a, const tr_nearby_friend_t *b);
bool tr_friends_live(const tr_nearby_friend_t *e, tr_nearby_friend_list_t of);
/* Takes the slots in `drop` out of a list, then appends `who`, whose card is owned from then on;
 * false, with the card freed, when there is no room. */
bool tr_friends_place(tr_friends_data_t *d, tr_nearby_friend_list_t of, const bool drop[TR_FRIENDS_SLOTS],
                      tr_nearby_friend_t *who);
/* Marks the live requests of this person gone. */
void tr_friends_end_requests(tr_nearby_friends_t *f, tr_friends_data_t *d, const tr_nearby_friend_t *who);
void tr_friends_bump(const tr_nearby_friends_t *f, tr_nearby_friend_t *e);
tr_card_t *tr_friends_card_copy(const tr_card_t *c);
#endif
