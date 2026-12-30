#pragma once

/* Shared by gd_remote.c (being controlled) and gd_remote_page.c (controlling another device, and
 * what the hub page sees and does). */

#include "gd_remote.h"
#include "gd_remote_wire.h"
#include "input/tr_gamepad.h"
#include "tr_input.h"
#include "input/tr_uinput_remote.h"

#include <pthread.h>
#include <stdatomic.h>

#define SERVICE "remote"
#define IN_MAX 4
#define OUT_MAX 8
#define ASKED_MAX 64
#define BATCH_MAX 64
#define TICK_MS 50
#define NOTICE_MS (24 * 60 * 60 * 1000)
#define ID_LEN TR_NEARBY_ID_LEN

/* A device that controls this computer */
typedef struct {
    tr_nearby_channel_t *ch; /* NULL: the place is free */
    char name[64];
    bool own, over; /* over: nothing more of it is acted on */
    bool by_call;   /* let in by the call: ends with it */
    gd_remote_held_t held;
    gd_gamepad_t *pad;
    uint32_t pad_seq;
    pthread_t notice;
    bool noticing;
    atomic_bool quiet; /* ends the notice */
#ifdef GHOSTDESK_TEST_HOOKS
    uint64_t ch_id;
    uint64_t rx_packets;
#endif
} in_t;

/* A device that this computer controls, or did */
typedef struct {
    char id[ID_LEN + 1]; /* empty: the place is free */
    char channel[17];
    tr_nearby_channel_t *ch; /* once open */
    bool closed;
    char why[16];
    bool text, pointer, nav, gamepad;
    char need[16];
    int64_t untyped;
#ifdef GHOSTDESK_TEST_HOOKS
    uint64_t ch_id;
#endif
} out_t;

struct gd_remote {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    pthread_t ticker;
    pthread_mutex_t mu; /* guards what follows; never held around gd_services_changed() */
    pthread_cond_t cond;
    bool stopping;
    tr_uinput_remote_t *device; /* while somebody controls */
    tr_input_t *input;          /* for the keyboard layout; likewise */
    in_t in[IN_MAX];
    out_t out[OUT_MAX];
    char asked[ASKED_MAX][ID_LEN + 1]; /* friends the owner was asked about */
    size_t asked_next;
#ifdef GHOSTDESK_TEST_HOOKS
    uint64_t next_ch_id;
#endif
};

/* All that follows: with the lock held. */
/* Releases all that this one holds, at once. */
void gd_remote_end(gd_remote_t *r, in_t *s);
/* A channel asked for here. Returns why it must be closed, or NULL. */
const char *gd_remote_sender_open(gd_remote_t *r, tr_nearby_channel_t *ch, const tr_jv_t *answer_args);
void gd_remote_sender_packet(gd_remote_t *r, const tr_nearby_channel_t *ch, const uint8_t *data, size_t len);
void gd_remote_sender_close(gd_remote_t *r, const tr_nearby_channel_t *ch, const char *reason);

/* gd_remote_page.c: the service's part of the hub state, and its actions; these lock. */
void gd_remote_state(void *self, tr_jb_t *jb);
int gd_remote_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
