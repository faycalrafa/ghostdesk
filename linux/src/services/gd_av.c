#define TR_NEARBY_NOTIFY_INTERNAL
#include "gd_av_internal.h"

#include "nearby/tr_nearby_notify.h"
#include "tr_settings.h"

#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

/* ---- sound and pictures ---- */

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

/* On the sound thread: what apps play into our output, sent in blocks of 20 ms. */
static void on_samples(void *user, const int16_t *samples, size_t frames) {
    session_t *s = user;
    while (frames) {
        const size_t room = FRAMES - s->captured / 2, n = frames < room ? frames : room;
        memcpy(s->capture + s->captured, samples, n * 2 * sizeof(int16_t));
        s->captured += n * 2;
        samples += n * 2;
        frames -= n;
        if (s->captured < 2 * FRAMES) break;
        s->captured = 0;
        uint8_t packet[2 + 4 * FRAMES];
        packet[0] = (uint8_t)(s->seq >> 8);
        packet[1] = (uint8_t)s->seq++;
        for (size_t i = 0; i < 2 * FRAMES; ++i) {
            packet[2 + 2 * i] = (uint8_t)s->capture[i];
            packet[3 + 2 * i] = (uint8_t)((uint16_t)s->capture[i] >> 8);
        }
        if (!atomic_load(&s->muted)) (void)tr_nearby_channel_send(s->ch, SOUND, packet, sizeof(packet), true);
    }
}

/* Ends what this computer plays or shows for a session. With the lock held. */
void gd_av_drop_devices(session_t *s) {
    gd_audio_close(s->audio);
    s->audio = NULL;
    gd_jitter_free(s->jitter);
    s->jitter = NULL;
    gd_vcam_close(s->cam);
    s->cam = NULL;
}

/* With the lock held. */
static bool make_devices(session_t *s) {
    gd_audio_config_t cfg = {.rate = RATE, .channels = s->mode == SPEAKER ? 2 : 1, .label = s->name, .user = s};
    if (s->mode == CAMERA) return (s->cam = gd_vcam_open(s->name, s->width, s->height, s->fps)) != NULL;
    if (!s->out) cfg.kind = GD_AUDIO_PLAY;
    else if (s->mode == MIC) cfg.kind = GD_AUDIO_SOURCE;
    else cfg.kind = GD_AUDIO_SINK, cfg.on_samples = on_samples;
    if (cfg.kind != GD_AUDIO_SINK && !(s->jitter = gd_jitter_new((size_t)cfg.channels * FRAMES))) return false;
    return (s->audio = gd_audio_open(&cfg)) != NULL;
}

static void *tick_main(void *arg) {
    gd_av_t *a = arg;
    struct timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    pthread_mutex_lock(&a->mu);
    while (!a->stopping) {
        bool any = false;
        for (size_t i = 0; i < SLOTS; ++i) {
            session_t *s = &a->s[i];
            if (!s->jitter) continue;
            any = true;
            int16_t out[2 * FRAMES];
            const size_t n = s->mode == SPEAKER ? 2 * FRAMES : FRAMES;
            if (!gd_jitter_pull(s->jitter, out, now_ms()) || atomic_load(&s->muted)) continue;
            for (size_t k = 0; k < n; ++k) out[k] = (int16_t)(out[k] * s->volume / 100);
            gd_audio_write(s->audio, out, FRAMES);
        }
        if (!any) {
            pthread_cond_wait(&a->cond, &a->mu);
            clock_gettime(CLOCK_MONOTONIC, &next);
            continue;
        }
        pthread_mutex_unlock(&a->mu);
        next.tv_nsec += GD_JITTER_BLOCK_MS * 1000000;
        if (next.tv_nsec >= 1000000000) next.tv_nsec -= 1000000000, ++next.tv_sec;
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL);
        pthread_mutex_lock(&a->mu);
    }
    pthread_mutex_unlock(&a->mu);
    return NULL;
}

/* ---- the notice with "Stop" ---- */

typedef struct {
    atomic_bool *quiet;
    tr_nearby_channel_t *ch;
    char name[64];
} notice_t;

static void *notice_main(void *arg) {
    notice_t *m = arg;
    char name[TR_NOTIFY_NAME_CAP], summary[TR_NOTIFY_NAME_CAP + 64], id[16] = "", out[16] = "";
    tr_notify_name(m->name, name);
    snprintf(summary, sizeof(summary), "%s plays sound on this computer", name);
    const char *show[] = {"-p", "-u", "critical", NULL};
    if (tr_notify_send(m->quiet, TR_NOTIFY_QUICK_MS, show, summary, "", id) == TR_NOTIFY_OK &&
        id[0] && strspn(id, "0123456789") == strlen(id)) {
        const char *ask[] = {"-u", "critical", "-r", id, "-A", "stop=Stop", NULL};
        tr_notify_result_t res = tr_notify_send(m->quiet, NOTICE_MS, ask, summary, "", out);
        if (res == TR_NOTIFY_OK && strcmp(out, "stop") == 0) tr_nearby_channel_close(m->ch, "ended");
        if (atomic_load(m->quiet)) { /* over: the question leaves the screen */
            const atomic_bool never = false;
            const char *done[] = {"-r", id, "-t", "3000", NULL};
            snprintf(summary, sizeof(summary), "%s no longer plays sound here", name);
            (void)tr_notify_send(&never, TR_NOTIFY_QUICK_MS, done, summary, "", NULL);
        }
    } else {
        (void)tr_notify_send(m->quiet, TR_NOTIFY_QUICK_MS, NULL, summary, "", NULL);
    }
    tr_nearby_channel_unref(m->ch);
    free(m);
    return NULL;
}

static void start_notice(session_t *s) {
    notice_t *m = calloc(1, sizeof(*m));
    if (!m) return;
    m->quiet = &s->quiet;
    m->ch = tr_nearby_channel_ref(s->ch);
    memcpy(m->name, s->name, sizeof(m->name));
    s->noticing = pthread_create(&s->notice, NULL, notice_main, m) == 0;
    if (s->noticing) return;
    tr_nearby_channel_unref(m->ch);
    free(m);
}

/* ---- the service; all with the lock held unless said ---- */

/* A free place, else one whose session is over and gone. */
session_t *gd_av_place(gd_av_t *a) {
    session_t *s = NULL;
    for (size_t i = 0; !s && i < SLOTS; ++i) {
        if (!a->s[i].used) s = &a->s[i];
    }
    for (size_t i = 0; !s && i < SLOTS; ++i) {
        if (a->s[i].closed && !a->s[i].ch) s = &a->s[i];
    }
    if (!s) return NULL;
    memset(s, 0, sizeof(*s));
    s->used = true;
    s->volume = 100;
    return s;
}

session_t *gd_av_by_channel(gd_av_t *a, const char *channel) {
    for (size_t i = 0; i < SLOTS; ++i) {
        if (a->s[i].used && strcmp(a->s[i].channel, channel) == 0) return &a->s[i];
    }
    return NULL;
}

static int playing_here(const gd_av_t *a) {
    int n = 0;
    for (size_t i = 0; i < SLOTS; ++i) n += a->s[i].used && !a->s[i].out && a->s[i].ch;
    return n;
}

int gd_av_mode_of(const tr_jv_t *v) {
    int m = 0;
    while (m < MODES && strcmp(tr_jv_str(v, ""), k_modes[m]) != 0) ++m;
    return m;
}

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_av_t *a = user;
    (void)answer_args;
    const int mode = gd_av_mode_of(tr_jv_get(ask->args, "mode"));
    pthread_mutex_lock(&a->mu);
    if (ask->relation == TR_NEARBY_STRANGER) *reason = "unpaired";
    else if (mode == MODES) *reason = "invalid";
    else if (mode != SPEAKER) *reason = "unavailable"; /* never this computer's microphone or camera */
    else if (playing_here(a) >= IN_MAX) *reason = "full";
    pthread_mutex_unlock(&a->mu);
    if (*reason) return TR_NEARBY_TURN_AWAY;
    return ask->relation == TR_NEARBY_OWN ? TR_NEARBY_LET_IN : TR_NEARBY_ASK_OWNER;
}

/* A device that plays here. Returns why not, or NULL. */
static const char *admit(gd_av_t *a, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask) {
    if (gd_av_mode_of(tr_jv_get(ask->args, "mode")) != SPEAKER) return "unavailable";
    /* Checked again: the owner may have changed their mind since judge(). */
    if (ask->relation == TR_NEARBY_OWN ? !tr_nearby_trust_find(a->trust, ask->id, NULL)
                                       : !tr_nearby_friends_find(tr_nearby_friends_of(a->n), ask->id, NULL)) {
        return "permission";
    }
    session_t *s = playing_here(a) < IN_MAX ? gd_av_place(a) : NULL;
    if (!s) return "full";
    snprintf(s->channel, sizeof(s->channel), "%s", tr_nearby_channel_id(ch));
    snprintf(s->device, sizeof(s->device), "%s", ask->id);
    snprintf(s->name, sizeof(s->name), "%s", ask->name);
    s->mode = SPEAKER;
    if (!make_devices(s)) {
        gd_av_drop_devices(s);
        s->used = false;
        return "unavailable";
    }
    s->ch = tr_nearby_channel_ref(ch);
    start_notice(s);
    pthread_cond_signal(&a->cond);
    return NULL;
}

/* A device asked from here has accepted. */
static const char *accepted(gd_av_t *a, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                            const tr_jv_t *args) {
    session_t *s = gd_av_by_channel(a, tr_nearby_channel_id(ch));
    if (!s || !s->out || s->closed) return "ended";
    s->ch = tr_nearby_channel_ref(ch);
    snprintf(s->name, sizeof(s->name), "%s", ask->name);
    const int w = (int)tr_jv_i64(tr_jv_get(args, "width"), 0), h = (int)tr_jv_i64(tr_jv_get(args, "height"), 0);
    if (gd_vcam_size_ok(w, h)) s->width = w, s->height = h;
    if (!make_devices(s)) {
        gd_av_drop_devices(s);
        s->closed = true;
        snprintf(s->why, sizeof(s->why), "unavailable");
        return "unavailable";
    }
    pthread_cond_signal(&a->cond);
    return NULL;
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_av_t *a = user;
    pthread_mutex_lock(&a->mu);
    const char *why = tr_nearby_channel_incoming(ch) ? admit(a, ch, ask) : accepted(a, ch, ask, answer_args);
    pthread_mutex_unlock(&a->mu);
    if (why) tr_nearby_channel_close(ch, why);
    gd_av_sink_apply(a);
    gd_services_changed(a->services);
}

/* A new size takes the camera time: the lock is given up, so that sound goes on. The session keeps
 * its place meanwhile, as only the thread of its channel, this one, can free it. */
static void resize(gd_av_t *a, session_t *s, int width, int height, int fps) {
    gd_vcam_t *cam = s->cam;
    char name[sizeof(s->name)];
    memcpy(name, s->name, sizeof(name));
    s->cam = NULL;
    s->resizing = true;
    s->width = width, s->height = height, s->fps = fps;
    pthread_mutex_unlock(&a->mu);
    gd_vcam_close(cam);
    cam = gd_vcam_open(name, width, height, fps);
    pthread_mutex_lock(&a->mu);
    s->resizing = false;
    if (s->used && !s->closed && !a->stopping) {
        s->cam = cam;
        return;
    }
    pthread_mutex_unlock(&a->mu); /* stopped meanwhile */
    gd_vcam_close(cam);
    pthread_mutex_lock(&a->mu);
}

/* Returns whether what the page shows changed. With the lock held. */
static bool message(gd_av_t *a, session_t *s, const tr_jv_t *root) {
    const char *t = tr_jv_str(tr_jv_get(root, "t"), "");
    if (!s->out && strcmp(t, "mute") == 0 && tr_jv_is_bool(tr_jv_get(root, "on"))) {
        atomic_store(&s->muted, tr_jv_bool(tr_jv_get(root, "on"), false));
        return true;
    }
    if (!s->out && strcmp(t, "volume") == 0) {
        const int64_t level = tr_jv_i64(tr_jv_get(root, "level"), -1);
        if (level < 0 || level > 100) return false;
        s->volume = (int)level;
        return true;
    }
    if (s->out && s->mode == CAMERA && strcmp(t, "size") == 0) {
        const int w = (int)tr_jv_i64(tr_jv_get(root, "width"), 0), h = (int)tr_jv_i64(tr_jv_get(root, "height"), 0);
        const int fps = (int)tr_jv_i64(tr_jv_get(root, "fps"), 30);
        if (!gd_vcam_size_ok(w, h) || (w == s->width && h == s->height) || s->resizing) return false;
        resize(a, s, w, h, fps);
        return true;
    }
    return false;
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_av_t *a = user;
    bool changed = false;
    pthread_mutex_lock(&a->mu);
    session_t *s = gd_av_by_channel(a, tr_nearby_channel_id(ch));
    if (!s || s->closed) {
        /* nothing: it is ending */
    } else if (kind == SOUND && s->jitter) {
        const size_t n = s->mode == SPEAKER ? 2 * FRAMES : FRAMES;
        if (len == 2 + 2 * n) {
            int16_t block[2 * FRAMES];
            for (size_t i = 0; i < n; ++i) block[i] = (int16_t)(data[2 + 2 * i] | data[3 + 2 * i] << 8);
            gd_jitter_push(s->jitter, (uint16_t)(data[0] << 8 | data[1]), block, now_ms());
        }
    } else if (kind == PICTURE && s->cam && !atomic_load(&s->muted)) {
        (void)gd_vcam_write(s->cam, data, len); /* a bad one is dropped */
    } else if (kind == TR_NEARBY_PACKET_JSON) {
        tr_jv_t *root = tr_json_parse((const char *)data, len);
        changed = message(a, s, root);
        tr_json_free(root);
    }
    pthread_mutex_unlock(&a->mu);
    if (changed) gd_services_changed(a->services);
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_av_t *a = user;
    pthread_t notice;
    bool noticing = false;
    pthread_mutex_lock(&a->mu);
    session_t *s = gd_av_by_channel(a, tr_nearby_channel_id(ch));
    if (s) {
        gd_av_drop_devices(s);
        atomic_store(&s->quiet, true);
        noticing = s->noticing;
        notice = s->notice;
        s->noticing = false;
        if (!s->closed) snprintf(s->why, sizeof(s->why), "%s", reason);
        s->closed = true;
    }
    pthread_mutex_unlock(&a->mu);
    if (noticing) pthread_join(notice, NULL); /* the place stays ours while s->ch is set */
    pthread_mutex_lock(&a->mu);
    if (s) {
        tr_nearby_channel_unref(s->ch);
        s->ch = NULL;
        if (!s->out) s->used = false;
    }
    pthread_mutex_unlock(&a->mu);
    gd_av_sink_apply(a);
    gd_services_changed(a->services);
}

/* ---- life ---- */

/* After the nearby engine stopped, so no channel calls back any more. */
static void stop(void *self) {
    gd_av_t *a = self;
    pthread_mutex_lock(&a->mu);
    a->stopping = true;
    pthread_cond_signal(&a->cond);
    pthread_mutex_unlock(&a->mu);
    pthread_join(a->ticker, NULL);
    for (size_t i = 0; i < SLOTS; ++i) {
        session_t *s = &a->s[i];
        gd_av_drop_devices(s);
        atomic_store(&s->quiet, true);
        if (s->noticing) pthread_join(s->notice, NULL);
        tr_nearby_channel_unref(s->ch);
    }
    gd_av_sink_apply(a);
    pthread_cond_destroy(&a->cond);
    pthread_mutex_destroy(&a->sink_mu);
    pthread_mutex_destroy(&a->mu);
    free(a);
}

gd_av_t *gd_av_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    gd_av_t *a = calloc(1, sizeof(*a));
    char config[PATH_MAX - 32];
    if (!a || !tr_settings_config_dir(config, sizeof(config))) {
        free(a);
        return NULL;
    }
    (void)mkdir(config, 0700);
    snprintf(a->path, sizeof(a->path), "%s/av-restore.json", config);
    a->services = s;
    a->n = gd_services_nearby(s);
    a->trust = trust;
    pthread_mutex_init(&a->mu, NULL);
    pthread_mutex_init(&a->sink_mu, NULL);
    pthread_cond_init(&a->cond, NULL);
    gd_av_sink_restore(a); /* left by a crash */
    if (pthread_create(&a->ticker, NULL, tick_main, a) != 0) {
        pthread_cond_destroy(&a->cond);
        pthread_mutex_destroy(&a->sink_mu);
        pthread_mutex_destroy(&a->mu);
        free(a);
        return NULL;
    }
    const gd_service_ops_t ops = {.name = SERVICE, .state = gd_av_state, .action = gd_av_action, .stop = stop};
    if (!gd_services_add(s, &ops, a)) {
        stop(a);
        return NULL;
    }
    return a;
}

void gd_av_serve(gd_av_t *a) {
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = a, .fast_only = true};
    if (!tr_nearby_service_add(a->n, &service)) fprintf(stderr, "Sound and camera: the service could not be added\n");
}
