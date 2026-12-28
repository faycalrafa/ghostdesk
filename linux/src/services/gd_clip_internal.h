#pragma once

/* Shared by gd_clip.c (what arrives, and the life of the service) and gd_clip_page.c (what this
 * computer sends, and what the hub page sees and does). */

#include "gd_clip.h"

#include <pthread.h>
#include <stdint.h>

#define SERVICE "clip"
#define DATA 0xA0
#define TEXT_MAX (256u * 1024)
#define PICTURE_MAX (12u * 1024 * 1024)
#define PART_MAX (64u * 1024)
#define BT_PART_MAX (4u * 1024)
#define ACTIVE_MAX 4
#define SENDS 8
#define SHOWN_MS 10000
#define QUIET_MS 15000

/* What is on its way to this computer. */
typedef struct {
    tr_nearby_channel_t *ch; /* NULL: free. Its own thread alone touches the bytes. */
    char device[TR_NEARBY_ID_LEN + 1];
    const char *mime;
    uint8_t *data;
    size_t size, got;
} in_t;

typedef enum { SENDING, DONE, FAILED } phase_t;

/* What this computer sends, and how it went. */
typedef struct {
    char channel[17], device[TR_NEARBY_ID_LEN + 1], why[16];
    phase_t phase;
    tr_nearby_channel_t *ch; /* from on_open to on_close */
    bool opened, ended;      /* "end" was queued */
    uint8_t *data;
    size_t len, at;
    int64_t done_ms;
} out_t;

typedef struct {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    pthread_t sender;
    pthread_mutex_t mu; /* guards what follows */
    pthread_cond_t cond;
    bool stopping;
    in_t in[ACTIVE_MAX];
    out_t out[SENDS]; /* oldest first */
    size_t outs;
} gd_clip_t;

int64_t gd_clip_now_ms(void);
void gd_clip_wipe(uint8_t **data, size_t len);
/* The type of a clipboard entry, or NULL; and how large it may be. */
const char *gd_clip_mime(const char *type);

/* gd_clip_page.c. With the lock held: */
size_t gd_clip_active(const gd_clip_t *c);
void gd_clip_finish(out_t *o, const char *why); /* NULL: it arrived */
void gd_clip_release_out(out_t *o);
out_t *gd_clip_out(gd_clip_t *c, const char *channel);
/* These lock. */
void *gd_clip_sender(void *arg);
void gd_clip_state(void *self, tr_jb_t *jb);
int gd_clip_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
