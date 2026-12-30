#pragma once

/* Shared by gd_share.c (the service, the sharing side and the clock), gd_share_visit.c (the other
 * device's folders) and gd_share_page.c (what the hub page sees and does). */

#include "gd_share.h"
#include "gd_share_store.h"
#include "transfer/tr_transfer.h"

#include <pthread.h>
#include <stdatomic.h>

#define SERVICE "folder"
#define DATA 0x40
#define R_MAX (INT64_C(1) << 31)
#define LINKS_MAX TR_NEARBY_CHANNELS_MAX
#define IDLE_MS 60000 /* a transfer that moves no byte for this long is given up */
#define ENTRIES_MAX 2000 /* of one folder, as the page holds them */
#define PUTS_MAX 64
#define PICKED_MAX 32768 /* chosen paths, one in each line */

/* Bytes going out of a file, at either end. */
typedef struct {
    int fd; /* -1: none */
    uint64_t size, done;
    bool ready; /* the other side takes them */
    bool ended; /* all said, "end" too */
} outflow_t;

/* A device that looks into folders of this computer. The place (`ch`, `device`, `offer`) is guarded
 * by the big lock; everything about the transfer by `io`, which is also held during its disk work.
 * `io` is taken before the big lock, never after it, and the big lock is never held for that work. */
typedef struct {
    pthread_mutex_t io;
    tr_nearby_channel_t *ch; /* NULL: the place is free */
    char device[TR_NEARBY_ID_LEN + 1];
    char *offer; /* the shares it was last told of */
    int64_t r;   /* of the transfer under way, else 0 */
    bool upload, replace;
    char share[GD_SHARE_ID_LEN + 1];
    outflow_t out;
    gd_share_put_t put;
    uint64_t moved_ms;
} link_t;

typedef struct {
    char id[GD_SHARE_ID_LEN + 1];
    char name[GD_SHARE_LABEL_CAP];
    gd_share_level_t level;
} offered_t;

typedef enum { VISIT_NONE, VISIT_OPENING, VISIT_OPEN, VISIT_CLOSED } visit_state_t;
typedef enum { MOVE_NONE, MOVE_RUNNING, MOVE_DONE, MOVE_FAILED, MOVE_CANCELLED } move_state_t;

/* The one device whose folders this computer looks into. */
typedef struct {
    visit_state_t state;
    tr_nearby_channel_t *ch;
    char channel[17], device[TR_NEARBY_ID_LEN + 1];
    char why[16];
    size_t shares;
    offered_t offered[GD_SHARES_MAX];
    char share[GD_SHARE_ID_LEN + 1], path[GD_SHARE_PATH_MAX + 1]; /* the folder shown */
    gd_share_entry_t *entries;
    size_t count;
    bool more;
    int64_t next_r, list_r, op_r;
    bool append;
    char note[16]; /* why the last request did not work */

    move_state_t move;
    bool put, started; /* the direction; a download has its file */
    int64_t r;
    char name[GD_SHARE_NAME_BYTES], move_why[16];
    char move_share[GD_SHARE_ID_LEN + 1], move_path[GD_SHARE_PATH_MAX + 1];
    uint64_t done, size, moved_ms;
    outflow_t out;
    tr_upload_handle_t down;
    char *queue[PUTS_MAX]; /* local files still to be sent */
    size_t queued, next;
    char log_id[49], saved[1024]; /* in the list of transfers, and where a download went */
    char *ref;                    /* what begins it again */
    char *pending;                /* a `ref` to begin with once the device answers */
    double speed;
    uint64_t told, told_ms;
} visit_t;

/* What a device shares with this computer, as it last said. */
typedef struct {
    char id[TR_NEARBY_ID_LEN + 1]; /* "": free */
    size_t count;                  /* 0: nothing, or not known */
    char name[GD_SHARES_MAX][GD_SHARE_LABEL_CAP];
    char channel[17]; /* while it is asked */
    uint64_t asked_ms;
} seen_t;

typedef enum { PICK_IDLE, PICK_OPEN, PICK_DONE, PICK_UNAVAILABLE } pick_state_t;

struct gd_folder {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    tr_transfer_t *transfer;
    pthread_t tick, cleaner, picker;
    bool cleaning, picking; /* a thread to join */
    atomic_bool stopping;
    pthread_mutex_t mu; /* guards what follows; never held around gd_services_changed() */
    pthread_cond_t cond;
    gd_share_store_t store;
    link_t links[LINKS_MAX];
    visit_t visit;
    seen_t *seen; /* TR_NEARBY_DEVICES_MAX of them */
    char seen_path[PATH_MAX];
    uint64_t looked_ms, look_ms; /* when the page asked, and when it was last seen to */
    bool progress; /* the page has not heard of the newest bytes */
    pick_state_t pick;
    bool pick_files; /* files to upload, else a folder to share */
    uint64_t pick_n; /* counts the dialogs, so that a page knows its own */
    char picked[PICKED_MAX];
};

uint64_t gd_share_now_ms(void);
/* A string without a NUL inside, or NULL. */
const char *gd_share_str(const tr_jv_t *v);
void gd_share_begin(tr_jb_t *jb, const char *t, int64_t r);
bool gd_share_send(tr_nearby_channel_t *ch, tr_jb_t *jb);

/* Sends what the queue has room for, and "end" after the last byte. A reason when it failed. The
 * caller holds what guards `out`. */
const char *gd_share_flow(tr_nearby_channel_t *ch, outflow_t *out, int64_t r);

/* gd_share_serve.c: the sharing side. */
/* The shares of `device` as JSON, with "t" unless NULL. With the lock held. */
void gd_share_offer_json(gd_folder_t *f, const char *device, const char *t, tr_jb_t *jb);
/* Forgets the transfer of this device; what was half written goes. With `io` held. */
void gd_share_drop(link_t *l);
/* What the device sent. With `io` held and the lock not. */
void gd_share_from_visitor(gd_folder_t *f, link_t *l, uint8_t kind, const uint8_t *data, size_t len,
                           const tr_jv_t *root);
/* The clock's turn of one device. Called with the lock held, which it may give up for a while.
 * True while bytes wait to go. */
bool gd_share_link_tick(gd_folder_t *f, link_t *l);

/* gd_share_visit.c: with the lock held. */
void gd_share_visit_reset(gd_folder_t *f);
void gd_share_visit_open(gd_folder_t *f, tr_nearby_channel_t *ch, const tr_jv_t *args);
void gd_share_visit_packet(gd_folder_t *f, uint8_t kind, const uint8_t *data, size_t len, const tr_jv_t *root);
void gd_share_visit_closed(gd_folder_t *f, const char *reason);
void gd_share_visit_tick(gd_folder_t *f);
void gd_share_visit_list(gd_folder_t *f, const char *share, const char *path, const char *after);
bool gd_share_visit_get(gd_folder_t *f, const char *share, const char *path);
/* Takes the strings. */
bool gd_share_visit_put(gd_folder_t *f, const char *share, const char *path, char **files, size_t count);
bool gd_share_visit_change(gd_folder_t *f, const char *t, const char *share, const char *path, const char *to,
                           bool recursive);
void gd_share_visit_cancel(gd_folder_t *f);
/* Tells the list of transfers how the present one is. */
void gd_share_visit_log(gd_folder_t *f);
/* A gd_transfer_act_fn (gd_transfer_log.h); locks. */
struct gd_transfer;
int gd_share_transfer(void *user, const char *what, const struct gd_transfer *t, char *err, size_t cap);

/* gd_share_look.c: who shares with this computer. With the lock held. */
void gd_share_look_load(gd_folder_t *f, const char *path);
/* Asks the devices in reach, at most four at once, while the page looks. */
void gd_share_look_tick(gd_folder_t *f);
void gd_share_look_open(gd_folder_t *f, tr_nearby_channel_t *ch, const tr_jv_t *args);
void gd_share_look_closed(gd_folder_t *f, const tr_nearby_channel_t *ch, const char *reason);
void gd_share_look_json(const gd_folder_t *f, tr_jb_t *jb);

/* gd_share_page.c: both lock. */
void gd_share_state(void *self, tr_jb_t *jb);
int gd_share_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
