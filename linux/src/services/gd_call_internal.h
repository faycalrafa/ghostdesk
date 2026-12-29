#pragma once

#include "gd_call.h"
#include "nearby/tr_nearby_notify.h"

#include <pthread.h>
#include <stdbool.h>

#define CALL_SIGNALS_MAX 64
#define CALL_SDP_MAX 60000
#define CALL_ICE_MAX 1000
#define CALL_MID_MAX 16
#define CALL_ASK_MS 30000 /* a question not answered by then counts as no */
#define CALL_WAIT_MS 8000 /* for the desktop app to take a look at this screen */

typedef enum { CALL_IDLE, CALL_RINGING_OUT, CALL_RINGING_IN, CALL_OPEN } call_state_t;

typedef struct gd_call_bridge gd_call_bridge_t;

typedef struct {
    bool mic, cam, screen, window;
    int w, h; /* of the shared screen; 0: not said */
} call_media_t;

/* One "sdp" or "ice" of the other side, for the page. */
typedef struct {
    uint64_t n; /* 0: empty */
    bool ice;
    char *text; /* the sdp, or the candidate */
    char word[CALL_MID_MAX + 1]; /* "offer" or "answer", or the mid */
    int line;
} call_signal_t;

/* One device of the contact that was asked. */
typedef struct {
    char device[TR_NEARBY_ID_LEN + 1];
    tr_nearby_channel_t *ch; /* NULL until it is let in */
    bool done;
} call_leg_t;

/* What is done once the lock is released. */
typedef struct {
    bool changed, over; /* `over`: it stopped ringing here */
    bool line, out;
    int64_t ms;
    char contact[TR_NEARBY_ID_LEN + 1], id[17], why[16];
} call_after_t;

struct gd_call {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_notify_t *notify;
    gd_people_t people;
    pthread_t ticker;
    bool ticking;

    pthread_mutex_t mu; /* guards what follows */
    pthread_cond_t cond;
    bool quit;
    call_state_t state;
    char id[17];
    char contact[TR_NEARBY_ID_LEN + 1];
    char name[64];
    char device[TR_NEARBY_ID_LEN + 1]; /* the other end, once known */
    bool incoming;
    tr_nearby_channel_t *ch; /* the chosen one */
    bool ch_reach;           /* it runs over the route `reach` */
    call_leg_t legs[TR_NEARBY_DEVICES_MAX];
    size_t leg_count;
    uintptr_t generation; /* of the calls made here: the tag of their channels */
    int64_t since;        /* ms since 1970 */
    int64_t started_ms, opened_ms; /* the clock of the ringing */
    call_media_t mine, theirs;
    char why[16]; /* of the last end */
    bool screen;  /* mode `screen` of an own device: no ringing */
    bool live, view_only, window; /* the `live` service; want=view; sharing a window */
    gd_call_t *other;             /* its sibling session (`call` <-> `live`) */
    bool looking; /* ringing out, and nobody is in reach yet: looked for over the Internet */
    /* "screen", "control" or "": the question of the other side and ours. */
    char ask[8], asked[8];
    int64_t ask_until;
    bool given, got; /* control: they may control this computer; this side may control theirs */
    uint32_t refused, stops; /* a "no" to a question of ours; a wish to end our sharing */
    call_signal_t signals[CALL_SIGNALS_MAX];
    uint64_t seq; /* of the last signal; never starts again */
    gd_call_bridge_t *bridge;
};

/* gd_call.c */
/* "say", "stop" and "ask" packets; `what` is "screen" or "control". */
void gd_call_send_what_locked(tr_nearby_channel_t *ch, const char *t, const char *what, int yes);
/* `_locked`: with `mu` held. */
int64_t gd_call_now_ms(void);
void gd_call_reset_locked(gd_call_t *c);
void gd_call_started_locked(gd_call_t *c);
void gd_call_open_locked(gd_call_t *c);
void gd_call_end_locked(gd_call_t *c, const char *why, call_after_t *after);
void gd_call_after(gd_call_t *c, const call_after_t *after);
bool gd_call_send_locked(tr_nearby_channel_t *ch, tr_jb_t *jb);
void gd_call_send_media_locked(gd_call_t *c);
void gd_call_signal_locked(gd_call_t *c, bool ice, const char *text, const char *word, int line);
bool gd_call_can_ring(void);
bool gd_call_take(gd_call_t *c, const char *id);
bool gd_call_hang_up(gd_call_t *c, const char *id);

/* gd_call_page.c */
/* While `looking`: calls as soon as a device is in reach, and gives up after 15 s. Without `mu`. */
void gd_call_look(gd_call_t *c);
void gd_call_state(void *self, tr_jb_t *jb);
int gd_call_action(void *self, const char *action, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
/* Shows the notification of a ringing call, or ends it. Without `mu`. */
void gd_call_ring(gd_call_t *c);

/* gd_call_bridge.c: a UDP socket on an own address whose datagrams go to `peer` through a stream of
 * `reach`, and back to who sent here last. `candidate` receives it as an ICE candidate. */
gd_call_bridge_t *gd_call_bridge_start(tr_nearby_t *n, const char *peer, char candidate[128]);
/* A datagram of the other side. */
void gd_call_bridge_give(gd_call_bridge_t *b, const uint8_t *data, size_t len);
/* Returns at once; `b` must not be used again. */
void gd_call_bridge_stop(gd_call_bridge_t *b);
