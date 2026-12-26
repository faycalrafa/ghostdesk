#pragma once

/* Shared by gd_av.c (the service and its devices), gd_av_sink.c (the default output) and
 * gd_av_page.c (what the hub page sees and does). */

#include "gd_av.h"

#include "services/gd_audio_io.h"
#include "services/gd_jitter.h"
#include "services/gd_vcam.h"

#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>

#define SERVICE "av"
#define SOUND 0x50
#define PICTURE 0x51
#define RATE 48000
#define FRAMES 960 /* 20 ms */
#define NOTICE_MS (24 * 60 * 60 * 1000)
#define IN_MAX 4 /* devices that play here */
#define SLOTS (IN_MAX + 4)

typedef enum { SPEAKER, MIC, CAMERA, MODES } mode_av_t;
static const char *const k_modes[MODES] = {"speaker", "mic", "camera"};

typedef struct {
    bool used, out, closed; /* out: this computer is the user of the other device */
    mode_av_t mode;
    tr_nearby_channel_t *ch; /* until on_close */
    char channel[17], device[TR_NEARBY_ID_LEN + 1], name[64], why[16];
    bool all, torch, front;
    atomic_bool muted;
    int volume, width, height, fps;
    gd_audio_t *audio;
    gd_jitter_t *jitter; /* what arrives: an incoming speaker, a microphone used here */
    gd_vcam_t *cam;
    bool resizing; /* the camera is being changed, without the lock: `cam` is NULL */
    int16_t capture[2 * FRAMES]; /* what apps play into our output; the sound thread's own */
    size_t captured;
    uint16_t seq;
    atomic_bool quiet; /* ends the notice */
    pthread_t notice;
    bool noticing;
} session_t;

struct gd_av {
    gd_services_t *services;
    tr_nearby_t *n;
    tr_nearby_trust_t *trust;
    char path[PATH_MAX]; /* av-restore.json */
    pthread_t ticker;
    pthread_mutex_t mu; /* the sessions; the sound callback never takes it */
    pthread_mutex_t sink_mu; /* the default output; taken before mu */
    pthread_cond_t cond;
    bool stopping;
    session_t s[SLOTS];
};

/* gd_av.c; all with the lock held. */
session_t *gd_av_place(gd_av_t *a);
session_t *gd_av_by_channel(gd_av_t *a, const char *channel);
int gd_av_mode_of(const tr_jv_t *v);
void gd_av_drop_devices(session_t *s);

/* gd_av_sink.c: the default output. Never call them with mu held. */
void gd_av_sink_restore(gd_av_t *a);
/* Makes it what the sessions ask for now. */
void gd_av_sink_apply(gd_av_t *a);

/* gd_av_page.c: state and action lock. */
void gd_av_state(void *self, tr_jb_t *jb);
int gd_av_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap);
