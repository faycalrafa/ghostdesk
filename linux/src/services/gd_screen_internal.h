#pragma once

/* Shared by gd_screen.c (this computer's picture, and the life of the service) and
 * gd_screen_page.c (pictures of other devices, and what the hub page sees and does). */

#include "gd_screen.h"

#include <pthread.h>
#include <stdatomic.h>

#define SERVICE "screen"
#define PICTURE 0x60
#define PART_MAX (TR_NEARBY_PACKET_MAX - 1) /* the kind counts too */
#define BYTES_MAX (32u << 20)
#define SIDE_MAX 16384
#define SHOTS 4 /* devices whose pictures are kept or on their way */

/* A picture; wiped when the last user lets go of it. */
typedef struct {
    atomic_int refs;
    size_t len;
    uint8_t data[];
} png_t;

typedef enum { ASKING, LOADING, READY, FAILED } phase_t;

/* A picture of another device */
typedef struct {
    bool used;
    phase_t phase;
    tr_nearby_channel_t *ch; /* from on_open to on_close */
    char channel[17], device[TR_NEARBY_ID_LEN + 1], why[16];
    int width, height;
    png_t *png; /* from the "image" message on */
    size_t done;
    int64_t until_ms; /* LOADING: too late then; READY and FAILED: forgotten then */
    int64_t told_ms;  /* when the page last heard of progress */
} shot_t;

struct gd_screen {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    pthread_t clock, worker;
    pthread_mutex_t mu; /* guards what follows */
    pthread_cond_t cond;
    bool stopping;
    gd_still_fn still;
    void *still_user;
    shot_t shots[SHOTS];
    struct { /* the one picture of this computer on its way */
        bool busy, waiting, late, ended;
        tr_nearby_channel_t *ch; /* while busy */
        char channel[17], name[64];
        int64_t until_ms;
    } job;
};

int64_t gd_screen_now_ms(void);
int64_t gd_screen_total_ms(void);
int64_t gd_screen_keep_ms(void);

/* gd_screen_page.c; the first five with the lock held. They return whether the page sees a change. */
bool gd_screen_shot_opened(gd_screen_t *g, tr_nearby_channel_t *ch);
bool gd_screen_shot_packet(gd_screen_t *g, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len);
bool gd_screen_shot_closed(gd_screen_t *g, tr_nearby_channel_t *ch, const char *reason);
/* Ends what is too late or too old, and lowers `next_ms` to when that is due again. */
bool gd_screen_shots_tick(gd_screen_t *g, int64_t now, int64_t *next_ms);
void gd_screen_shots_clear(gd_screen_t *g);
/* These two lock. */
void gd_screen_state(void *self, tr_jb_t *jb);
int gd_screen_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
