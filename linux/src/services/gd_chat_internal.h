#pragma once

/* Shared by gd_chat.c (contacts and channels), gd_chat_deliver.c (what goes over them),
 * gd_chat_page.c (what the hub page sees), gd_chat_actions.c and gd_chat_compose.c (what it does),
 * gd_chat_voice.c (voice messages), and for files gd_chat_media.c (the folder
 * and the lists of files), gd_chat_blob.c (small files, and sending) and gd_chat_fetch.c. What the
 * owner's other devices get and bring is in gd_chat_sync.c. */

#include "gd_chat.h"
#include "gd_chat_contacts.h"
#include "gd_chat_media.h"
#include "gd_chat_voice.h"
#include "gd_walkie.h"
#include "nearby/tr_nearby_notify.h"
#include "transfer/tr_transfer.h"

#include <pthread.h>
#include <stdatomic.h>
#include <sys/stat.h>
#include <time.h>

#define NOTICE_POINTS 120
#define OPEN_MESSAGES 100
#define SEEN_MAX 200 /* ids in one `seen` */
#define ASKED_MAX TR_NEARBY_PROMPTS_MAX
#define GD_CHAT_JOBS 64    /* threads that send bytes */
#define GD_CHAT_SENDS 32
#define GD_CHAT_FETCH_KEEP_MS (7LL * 24 * 60 * 60 * 1000)
#define GD_CHAT_FETCHES 32 /* large files running, waiting or failed */

typedef struct {
    gd_chat_log_t log; /* log.device is the contact id */
    int64_t noticed_ms;
    bool old; /* the last channel was one of version 1 */
} thread_t;

/* An open channel and what the other side showed when it was opened. */
typedef struct {
    tr_nearby_channel_t *ch;
    char contact[GD_CHAT_ID_LEN + 1];
    bool v2;
} link_t;

/* A thread that sends one file: a small one over a chat channel, or a large one over its own. */
typedef struct {
    gd_chat_t *chat;
    tr_nearby_channel_t *ch;
    char id[GD_CHAT_ID_LEN + 1]; /* the message */
    char contact[GD_CHAT_ID_LEN + 1];
    int fd;
    uint64_t size, from;
    bool fetch, paced;
    _Atomic uint64_t acked;
    atomic_bool stop, sent;
} gd_chat_job_t;

/* A received message that waits for its small file: one for each channel. */
typedef struct {
    tr_nearby_channel_t *ch; /* NULL: free */
    char contact[GD_CHAT_ID_LEN + 1];
    gd_chat_msg_t msg;
    gd_media_t *media;
    int tries;
    int64_t deadline;
} gd_chat_want_t;

/* A large file wanted from its holder. */
typedef struct {
    char *name; /* as sent; NULL: free */
    char message[GD_CHAT_ID_LEN + 1], contact[GD_CHAT_ID_LEN + 1], holder[GD_CHAT_ID_LEN + 1];
    uint64_t size, done;
    char channel[17]; /* "" while it waits */
    tr_nearby_channel_t *ch;
    int64_t try_ms, want_ms, told_ms;
    int tries;
    uint64_t told;
    double speed;
    const char *failed; /* "missing", "space" or "storage" */
    bool writing, busy, gone, paced, again;
    char by[8];
    int64_t saved_at;
    tr_upload_handle_t upload;
} gd_chat_fetch_t;

/* A large file that another device fetches from here, for the page. */
typedef struct {
    char message[GD_CHAT_ID_LEN + 1]; /* "": free */
    char contact[GD_CHAT_ID_LEN + 1], device[GD_CHAT_ID_LEN + 1], name[256];
    uint64_t size, done, told;
    int64_t told_ms;
    double speed;
    char channel[17];
    bool running;
    char by[8]; /* "me" or "them": who paused */
} gd_chat_send_t;

typedef struct {
    char media[PATH_MAX - 32];
    tr_transfer_t *transfer;
    gd_chat_job_t *jobs[GD_CHAT_JOBS];
    size_t running;
    gd_chat_want_t want[TR_NEARBY_CHANNELS_MAX];
    gd_chat_fetch_t fetch[GD_CHAT_FETCHES];
    gd_chat_send_t sends[GD_CHAT_SENDS];
    int64_t saved_ms;
    pthread_cond_t idle, tick;
    pthread_t watcher;
    bool watching, quit;
} gd_chat_files_t;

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
    size_t limit;                  /* how many of its messages */
    gd_chat_voice_t *voice;
    int64_t looked_ms;             /* when the page last asked for the state */
    struct {                       /* cards of strangers who wait for the owner, for "Block" */
        char device[GD_CHAT_ID_LEN + 1];
        tr_card_t card;
    } asked[ASKED_MAX];
    size_t asked_next;
    gd_chat_files_t files;
    void *mail; /* gd_chat_mail.c's: what waits to go to the nodes; freed with the chat */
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
/* The contact that `id` was joined into, or `id` itself. */
void gd_chat_follow(const gd_chat_t *c, const char *id, char out[GD_CHAT_ID_LEN + 1]);
/* One history into another; what is in memory of both is read again. */
void gd_chat_join(gd_chat_t *c, const char *from, const char *to);
/* With the lock held: the contact of a friend's device gets the card of the friendship. */
void gd_chat_adopt(gd_chat_t *c, const char *device);
void gd_chat_forget_thread(gd_chat_t *c, const char *contact); /* in memory only */
/* The contact, made and numbered when there is none; NULL when there is no room. */
gd_contact_t *gd_chat_contact(gd_chat_t *c, const char *id);
/* A contact's card takes this one's place; false without memory. */
/* A friend of this device is one of the person's devices, and showed the card itself. */
bool gd_chat_friends_person(const gd_chat_t *c, const tr_card_t *card);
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
/* The page shows this contact now. */
bool gd_chat_viewed(gd_chat_t *c, const char *contact);
/* The oldest message that waits, or else what was read here and not yet told. */
void gd_chat_flush(gd_chat_t *c, const thread_t *t, const link_t *l);
/* Whether this message still has to be sent, to a peer of this version. */
bool gd_chat_may_go(const gd_chat_t *c, const gd_chat_msg_t *m, bool v2);
/* The `msg` of contract C4, over a channel or sealed. */
void gd_chat_msg_wire(tr_jb_t *jb, const gd_chat_msg_t *m, bool v2);
/* Reads a received `msg`: 1 with `m` to be freed, 0 a kind of a later version that is taken and
 * not kept, -1 nothing to be taken. */
int gd_chat_msg_take(const tr_jv_t *root, bool v2, gd_chat_msg_t *m);
/* Is there something to send over a channel of this version? */
bool gd_chat_waits(const gd_chat_t *c, const thread_t *t, bool v2);
void gd_chat_acknowledged(gd_chat_t *c, thread_t *t, const link_t *l, const char *id);
/* A message received; `name` and `notice` get what to show of it, if anything. */
void gd_chat_receive(gd_chat_t *c, const link_t *l, const tr_jv_t *root, char name[64], char **notice);
/* What a notification says of a message from `name`, or NULL; the caller frees it. */
char *gd_chat_notice(const char *name, const gd_chat_msg_t *m);
/* Stores a received message and notes what to show of it. True when it is to be acknowledged. */
bool gd_chat_keep(gd_chat_t *c, const char *contact, gd_chat_msg_t *m, char name[64], char **notice);
/* "seen" and "seenok" */
void gd_chat_seen(gd_chat_t *c, thread_t *t, const link_t *l, const tr_jv_t *root, bool answer);

/* gd_chat_page.c and gd_chat_actions.c: the service's part of the hub state, and its actions; these
 * lock. */
void gd_chat_state(void *self, tr_jb_t *jb);
gd_talk_t gd_chat_talk_of(gd_chat_t *c, const char *device_id, char contact[GD_CHAT_ID_LEN + 1]);
/* A gd_transfer_act_fn (gd_transfer_log.h), without the lock. */
struct gd_transfer;
int gd_chat_transfer(void *user, const char *what, const struct gd_transfer *t, char *err, size_t cap);
int gd_chat_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);

/* Closes the channels of this contact. */
void gd_chat_end(gd_chat_t *c, const char *contact);

/* gd_chat_compose.c: new messages, for gd_chat_actions.c; with the lock held. `id` is the contact of
 * `given`, which may be a device. */
/* The device's name, or else what the contact or the lists call it; false when nobody knows it. */
bool gd_chat_known(gd_chat_t *c, const char *id, char name[64]);
/* The contact that is there, or one for a device that is known; NULL else. */
gd_contact_t *gd_chat_reach(gd_chat_t *c, const char *given, const char *id);
gd_chat_msg_t *gd_chat_message_of(const thread_t *t, const char *id);
int gd_chat_send_text(gd_chat_t *c, const char *given, const char *id, const tr_jv_t *body, char *err, size_t cap);
int gd_chat_send_ask(gd_chat_t *c, const char *given, const char *id, const tr_jv_t *body, char *err, size_t cap);
int gd_chat_react(gd_chat_t *c, const char *given, const char *id, const char *message, const tr_jv_t *body,
                  char *err, size_t cap);
int gd_chat_send_file(gd_chat_t *c, const char *given, const char *id, const tr_jv_t *body, char *err, size_t cap);
/* chat/record */
int gd_chat_record(gd_chat_t *c, const char *given, const char *id, const tr_jv_t *body, char *err, size_t cap);

/* gd_chat_media.c. offers.json and saved.json: */
/* The file offered with this message, if it is still the same; -1 else. */
int gd_chat_offer_open(const gd_chat_t *c, const char *id, uint64_t size);
bool gd_chat_offer_paused(const gd_chat_t *c, const char *id);
bool gd_chat_offer_pause(const gd_chat_t *c, const char *id, bool pause);
void gd_chat_saved_put(const gd_chat_t *c, const char *id, const char *path);
/* {message id: path}; NULL without one. The caller frees it. */
tr_jv_t *gd_chat_saved_read(const gd_chat_t *c);
/* A new file in Downloads under a cleaned, free form of the name; 0 when it was made. */
int gd_chat_download_begin(gd_chat_t *c, const char *name, tr_upload_handle_t *h);
/* Notes what is offered with a message: the path, and the size and time it has now. */
bool gd_chat_offer_put(const gd_chat_t *c, const char *id, const char *path, const struct stat *st);

/* gd_chat_blob.c */
/* The thread that ends a wait after 20 s without a packet. */
void *gd_chat_watch(void *chat);
void gd_chat_want_drop(gd_chat_want_t *w);
void gd_chat_media_limit(gd_chat_t *c);
/* Takes `fd`. */
bool gd_chat_send_start(gd_chat_t *c, tr_nearby_channel_t *ch, const char *contact, const char *id, int fd,
                        uint64_t size, bool fetch, uint64_t from, bool paced);
void gd_chat_job_got(gd_chat_t *c, const tr_nearby_channel_t *ch, uint64_t total);
/* A message with a small file: asks for the bytes unless they are here. Takes what `m` owns. */
void gd_chat_want(gd_chat_t *c, const link_t *l, gd_chat_msg_t *m, char name[64], char **notice);
/* "want", "blob", "end", "none" and 0x70; false for another packet. */
bool gd_chat_blob_packet(gd_chat_t *c, const link_t *l, uint8_t kind, const uint8_t *data, size_t len,
                         const tr_jv_t *root, char name[64], char **notice);
void gd_chat_blob_closed(gd_chat_t *c, const tr_nearby_channel_t *ch, const char *reason, char name[64],
                         char **notice);

/* gd_chat_fetch_serve.c */
bool gd_chat_sends_tick(gd_chat_t *c);
/* The thread of this job leaves: how far it came. */
void gd_chat_sends_job(gd_chat_t *c, const gd_chat_job_t *j);
void gd_chat_sends_closed(gd_chat_t *c, const tr_nearby_channel_t *ch, const char *reason);
int gd_chat_send_pause(gd_chat_t *c, const char *message, bool pause, char *err, size_t cap);
void gd_chat_sends_json(const gd_chat_t *c, tr_jb_t *jb);
/* gd_chat_fetch.c */
const char *gd_chat_fetch_state(const gd_chat_fetch_t *f);
/* Tells the list of transfers. `state` NULL: as it is now. `where`: saved there. */
void gd_chat_fetch_log(gd_chat_t *c, const gd_chat_fetch_t *f, const char *state, const char *where);
const char *gd_chat_fetch_refusal(gd_chat_t *c, const tr_nearby_service_ask_t *ask, const tr_card_t *card);
void gd_chat_fetch_serve(gd_chat_t *c, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                         const tr_card_t *card);
void gd_chat_fetch_open(gd_chat_t *c, tr_nearby_channel_t *ch);
bool gd_chat_fetch_packet(gd_chat_t *c, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len,
                          const tr_jv_t *root);
void gd_chat_fetch_closed(gd_chat_t *c, const tr_nearby_channel_t *ch, const char *reason);
void gd_chat_fetch_devices(gd_chat_t *c);
void gd_chat_fetch_pump(gd_chat_t *c);
void gd_chat_fetch_tick(gd_chat_t *c);
#ifdef TR_NEARBY_TEST_HOOKS
void gd_chat_fetch_test_clock(int64_t (*fn)(void));
#endif
int gd_chat_fetch_ask(gd_chat_t *c, const char *contact, const char *message, bool start, char *err, size_t cap);
int gd_chat_fetch_pause(gd_chat_t *c, const char *message, bool pause, char *err, size_t cap);
void gd_chat_fetch_save(gd_chat_t *c);
void gd_chat_fetch_load(gd_chat_t *c);
void gd_chat_files_recheck(gd_chat_t *c);
void gd_chat_fetch_free(gd_chat_t *c);

/* gd_chat_sync.c: for gd_sync, which holds no lock of its own meanwhile. All but the first lock. */
bool gd_chat_media_here(const gd_chat_t *c, const char *sha);
void gd_chat_epoch(gd_chat_t *c, char out[17]);
/* The number of the last change of the store. */
uint64_t gd_chat_clock(gd_chat_t *c);
/* The next changes after `since` as a JSON list of at most about `room` bytes, in rising order;
 * `*last` is the number of the last one. NULL without any: `*last` is then the store's number, up
 * to which there was nothing. The caller frees it. */
char *gd_chat_records(gd_chat_t *c, uint64_t since, size_t room, uint64_t *last);
/* Records of another own device: merged and on disk, what waits is sent, and the owner told of new
 * messages. Records that break the rules are skipped and counted. False when it is not on disk. */
bool gd_chat_merge(gd_chat_t *c, const tr_jv_t *list, bool *changed, size_t *skipped);
/* A computer of the owner has all changes up to this number: noted on own messages that wait. */
bool gd_chat_held(gd_chat_t *c, uint64_t upto);
/* A small file that a message names and that is not here, except the `count` in `not`. False
 * without one, or when the folder is full. */
bool gd_chat_media_missing(gd_chat_t *c, const char (*not)[65], size_t count, char sha[65], uint64_t *size);
/* It is here now: what waited for it goes. */
void gd_chat_media_got(gd_chat_t *c, const char *sha);
