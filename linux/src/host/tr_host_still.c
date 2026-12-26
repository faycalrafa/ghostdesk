#include "tr_host_still.h"

#include "capture/tr_portal_session.h"
#include "session/tr_kde_power.h"
#include "session/tr_session_lock.h"
#include "tr_capture.h"
#include "tr_host_internal.h"
#include "util/gd_png.h"

#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FRAME_WAIT_MS 5000
#define LOOK_MS 200 /* how often the wait looks whether the host stops */
#define DISPLAYS 16
#ifndef GD_STILL_DRM_DIR
#define GD_STILL_DRM_DIR "/sys/class/drm"
#endif

/* ---- may a picture be taken now? ---- */

static void read_word(const char *connector, const char *leaf, char out[16]) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s/%s", GD_STILL_DRM_DIR, connector, leaf);
    out[0] = '\0';
    FILE *f = fopen(path, "re");
    if (!f) return;
    if (!fgets(out, 16, f)) out[0] = '\0';
    out[strcspn(out, "\r\n")] = '\0';
    fclose(f);
}

/* Starting a capture wakes the screen, so this comes first. The kernel knows what the desktop did;
 * without a connected screen there, only what GhostDesk did itself is known. */
static bool screen_off(void) {
    bool connected = false, on = false;
    DIR *dir = opendir(GD_STILL_DRM_DIR);
    for (struct dirent *e; dir && (e = readdir(dir));) {
        char word[16];
        if (e->d_name[0] == '.' || !strchr(e->d_name, '-')) continue; /* "card1-eDP-1" */
        read_word(e->d_name, "status", word);
        if (strcmp(word, "connected") != 0) continue;
        connected = true;
        read_word(e->d_name, "dpms", word);
        on = on || strcmp(word, "Off") != 0;
    }
    if (dir) closedir(dir);
    return connected ? !on : gd_power_get_screen_state() == GD_DPMS_OFF;
}

/* The primary display; false when there is none. */
static bool primary(char out[64]) {
    tr_display_t list[DISPLAYS];
    const int count = tr_capture_list_displays(list, DISPLAYS);
    if (count <= 0) return false;
    int at = 0;
    while (at < count && !list[at].primary) ++at;
    snprintf(out, 64, "%s", list[at < count ? at : 0].id);
    return true;
}

/* A desktop that asks its owner before it shows the screen: only with a permission that was saved.
 * The session is opened as for a viewer, who may share it later, and stays open like theirs. */
static const char *portal_ready(tr_portal_session_t **held) {
    char token[1024] = "";
    const bool saved = tr_portal_token_load(token, sizeof(token)) && token[0];
    explicit_bzero(token, sizeof(token));
    if (!saved) return "permission";
    *held = tr_portal_phys_acquire(true);
    return *held ? NULL : "permission";
}

/* ---- the first frame ---- */

typedef struct {
    pthread_mutex_t mu;
    pthread_cond_t cond;
    bool done; /* a frame came, whether or not it could be copied */
    uint8_t *pixels;
    size_t size;
    uint32_t width, height, stride, format;
    bool y_invert;
} shot_t;

static void on_frame(const tr_frame_t *frame, void *user) {
    shot_t *s = user;
    pthread_mutex_lock(&s->mu);
    if (!s->done && frame->shm_data) {
        const size_t size = (size_t)frame->stride * frame->height;
        const bool fits = frame->width && frame->height && frame->width <= GD_PNG_SIDE_MAX &&
                          frame->height <= GD_PNG_SIDE_MAX && frame->stride / 4 >= frame->width &&
                          size <= frame->shm_size;
        if (fits && (s->pixels = malloc(size))) {
            memcpy(s->pixels, frame->shm_data, size);
            s->size = size;
            s->width = frame->width;
            s->height = frame->height;
            s->stride = frame->stride;
            s->format = frame->drm_format;
            s->y_invert = frame->y_invert;
        }
        s->done = true;
        pthread_cond_signal(&s->cond);
    }
    pthread_mutex_unlock(&s->mu);
}

static bool stopping(tr_host_t *host) {
    pthread_mutex_lock(&host->mu);
    const bool stop = host->stopping;
    pthread_mutex_unlock(&host->mu);
    return stop;
}

static void wait_for_frame(tr_host_t *host, shot_t *s) {
    for (int waited = 0; waited < FRAME_WAIT_MS && !stopping(host); waited += LOOK_MS) {
        struct timespec until;
        clock_gettime(CLOCK_MONOTONIC, &until);
        until.tv_nsec += LOOK_MS * 1000000L;
        if (until.tv_nsec >= 1000000000L) until.tv_nsec -= 1000000000L, ++until.tv_sec;
        pthread_mutex_lock(&s->mu);
        int rc = 0;
        while (!s->done && rc == 0) rc = pthread_cond_timedwait(&s->cond, &s->mu, &until);
        const bool done = s->done;
        pthread_mutex_unlock(&s->mu);
        if (done) return;
    }
}

static const char *take(tr_host_t *host, shot_t *s) {
    char display[64] = "";
    if (gd_session_is_locked() || screen_off() || !primary(display)) return "unavailable";
    tr_portal_session_t *held = NULL;
    if (tr_capture_detect_backend() == TR_CAPTURE_BACKEND_PORTAL && !tr_portal_virtual_is_id(display)) {
        const char *why = portal_ready(&held);
        if (why) return why;
    }
    tr_capture_t *cap = tr_capture_create(display, 30, on_frame, s);
    if (cap) {
        tr_capture_disable_dmabuf(cap);
        tr_capture_set_show_cursor(cap, false);
        if (tr_capture_start(cap) == 0) {
            wait_for_frame(host, s);
            tr_capture_stop(cap); /* no callback runs after this */
        }
        tr_capture_destroy(cap);
    }
    if (held) tr_portal_session_unref(held);
    /* Locked while the picture was taken: then nobody gets it. */
    return s->pixels && !gd_session_is_locked() ? NULL : "unavailable";
}

const char *tr_host_still(tr_host_t *host, uint8_t **png, size_t *len, uint32_t *width, uint32_t *height) {
    static pthread_mutex_t one = PTHREAD_MUTEX_INITIALIZER;
    *png = NULL;
    *len = 0;
    *width = *height = 0;
    if (pthread_mutex_trylock(&one) != 0) return "full";
    shot_t s = {.done = false};
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_mutex_init(&s.mu, NULL);
    pthread_cond_init(&s.cond, &attr);
    pthread_condattr_destroy(&attr);
    const char *why = take(host, &s);
    if (!why && !gd_png_encode(s.pixels, s.width, s.height, s.stride, s.format, s.y_invert, png, len)) {
        why = "unavailable";
    }
    if (!why) *width = s.width, *height = s.height;
    if (s.pixels) explicit_bzero(s.pixels, s.size);
    free(s.pixels);
    pthread_cond_destroy(&s.cond);
    pthread_mutex_destroy(&s.mu);
    pthread_mutex_unlock(&one);
    return why;
}
