#include "gd_chat_voice.h"

#include "gd_chat_store.h" /* GD_CHAT_ID_LEN, GD_CHAT_SMALL */
#include "gd_tick.h"
#include "gd_voice.h"
#include "gd_walkie.h" /* the sound streams */

#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define PACKETS_MAX 15000 /* 5 minutes */
#define PACKETS_MIN 25    /* 0.5 s */
#define TAIL_TICKS 15     /* what the jitter buffer still holds */
#define TELL_MS 250

struct gd_chat_voice {
    gd_services_t *services;
    pthread_t thread;
    pthread_mutex_t mu; /* guards what follows */
    pthread_cond_t cond;
    bool quit;
    atomic_bool walkie_records, walkie_talks;

    gd_walkie_sound_t *mic;
    char contact[GD_CHAT_ID_LEN + 1]; /* "": no recording */
    bool recording;                   /* the microphone is open */
    gd_voice_enc_t *enc;
    uint8_t *data; /* GD_CHAT_SMALL bytes */
    size_t len, packets;
    uint64_t began;

    gd_walkie_sound_t *speaker;
    char message[GD_CHAT_ID_LEN + 1]; /* "": nothing plays */
    gd_voice_dec_t *dec;
    uint8_t *sound;
    size_t sound_len, at, played;
    int tail;
    uint16_t seq;
};

static uint64_t now_us(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000;
}

/* All that follows until the thread: with the lock held. */

/* What was recorded so far, while there is room. */
static void drain(gd_chat_voice_t *v) {
    int16_t block[GD_VOICE_FRAMES];
    while (v->recording && v->packets < PACKETS_MAX && v->len + 2 + GD_VOICE_MAX <= GD_CHAT_SMALL &&
           gd_walkie_sound_captured(v->mic, block)) {
        const int n = gd_voice_encode(v->enc, block, v->data + v->len + 2, GD_VOICE_MAX);
        if (!n) continue;
        v->data[v->len] = (uint8_t)(n >> 8);
        v->data[v->len + 1] = (uint8_t)n;
        v->len += 2 + (size_t)n;
        v->packets++;
    }
}

/* The microphone closes; what was recorded stays. */
static void close_mic(gd_chat_voice_t *v) {
    drain(v);
    v->recording = false;
    (void)gd_walkie_sound_record(v->mic, false);
}

static void forget_recording(gd_chat_voice_t *v) {
    if (v->recording) close_mic(v);
    gd_voice_encoder_free(v->enc);
    free(v->data);
    v->enc = NULL;
    v->data = NULL;
    v->len = v->packets = 0;
    v->contact[0] = '\0';
}

static void forget_playing(gd_chat_voice_t *v) {
    gd_walkie_sound_listen(v->speaker, false);
    gd_voice_decoder_free(v->dec);
    free(v->sound);
    v->dec = NULL;
    v->sound = NULL;
    v->sound_len = v->at = v->played = 0;
    v->message[0] = '\0';
}

/* The next block to the speaker; false when all was heard. */
static bool play_tick(gd_chat_voice_t *v, uint64_t now_ms) {
    int16_t block[GD_VOICE_FRAMES];
    while (v->at + 2 <= v->sound_len) {
        const size_t n = (size_t)v->sound[v->at] << 8 | v->sound[v->at + 1];
        const uint8_t *p = v->sound + v->at + 2;
        if (n > v->sound_len - v->at - 2) {
            v->at = v->sound_len; /* cut short */
            break;
        }
        v->at += 2 + n;
        if (!gd_voice_decode(v->dec, p, n, block)) continue; /* also one that is too long */
        gd_walkie_sound_hear(v->speaker, v->seq++, block, now_ms);
        v->played++;
        v->tail = TAIL_TICKS;
        break;
    }
    gd_walkie_sound_play(v->speaker, now_ms);
    return v->at + 2 <= v->sound_len || v->tail-- > 0;
}

static void *run(void *arg) {
    gd_chat_voice_t *v = arg;
    uint64_t next = now_us(), told = 0;
    pthread_mutex_lock(&v->mu);
    while (!v->quit) {
        if (!v->recording && !v->message[0]) {
            pthread_cond_wait(&v->cond, &v->mu);
            next = now_us();
            continue;
        }
        const uint64_t now = now_us() / 1000;
        bool changed = now - told >= TELL_MS;
        if (v->recording) {
            drain(v);
            if (v->packets >= PACKETS_MAX || v->len + 2 + GD_VOICE_MAX > GD_CHAT_SMALL ||
                now - v->began >= PACKETS_MAX * 20) {
                close_mic(v); /* it stays ready to be sent */
                changed = true;
            }
        }
        if (v->message[0] && !atomic_load(&v->walkie_talks) && !atomic_load(&v->walkie_records) && !play_tick(v, now)) {
            forget_playing(v);
            changed = true;
        }
        pthread_mutex_unlock(&v->mu);
        if (changed) {
            told = now;
            gd_services_changed(v->services);
        }
        next = gd_tick_next(next, now_us());
        const struct timespec at = {.tv_sec = (time_t)(next / 1000000), .tv_nsec = (long)(next % 1000000) * 1000};
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &at, NULL) == EINTR) {}
        pthread_mutex_lock(&v->mu);
    }
    pthread_mutex_unlock(&v->mu);
    return NULL;
}

gd_chat_voice_t *gd_chat_voice_new(gd_services_t *s) {
    gd_chat_voice_t *v = calloc(1, sizeof(*v));
    if (!v) return NULL;
    v->services = s;
    v->mic = gd_walkie_sound_new();
    v->speaker = gd_walkie_sound_new();
    pthread_mutex_init(&v->mu, NULL);
    pthread_cond_init(&v->cond, NULL);
    if (!v->mic || !v->speaker || pthread_create(&v->thread, NULL, run, v) != 0) {
        gd_walkie_sound_free(v->mic);
        gd_walkie_sound_free(v->speaker);
        pthread_cond_destroy(&v->cond);
        pthread_mutex_destroy(&v->mu);
        free(v);
        return NULL;
    }
    return v;
}

void gd_chat_voice_free(gd_chat_voice_t *v) {
    if (!v) return;
    pthread_mutex_lock(&v->mu);
    v->quit = true;
    pthread_cond_signal(&v->cond);
    pthread_mutex_unlock(&v->mu);
    pthread_join(v->thread, NULL);
    forget_recording(v);
    forget_playing(v);
    gd_walkie_sound_free(v->mic);
    gd_walkie_sound_free(v->speaker);
    pthread_cond_destroy(&v->cond);
    pthread_mutex_destroy(&v->mu);
    free(v);
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

int gd_chat_voice_record(gd_chat_voice_t *v, const char *contact, char *err, size_t cap) {
    if (!gd_voice_available()) return fail(409, "Voice messages need libopus on this computer.", err, cap);
    if (atomic_load(&v->walkie_records)) return fail(409, "The walkie-talkie is using the microphone.", err, cap);
    int status = 200;
    pthread_mutex_lock(&v->mu);
    if (v->contact[0]) {
        if (strcmp(v->contact, contact) != 0) status = fail(409, "Another voice message is being recorded.", err, cap);
    } else {
        forget_playing(v);
        v->enc = gd_voice_encoder_new();
        v->data = malloc(GD_CHAT_SMALL);
        if (!v->enc || !v->data || !gd_walkie_sound_record(v->mic, true)) {
            forget_recording(v);
            status = fail(503, "No microphone is available.", err, cap);
        } else {
            snprintf(v->contact, sizeof(v->contact), "%s", contact);
            v->recording = true;
            v->began = now_us() / 1000;
            pthread_cond_signal(&v->cond);
        }
    }
    pthread_mutex_unlock(&v->mu);
    return status;
}

uint8_t *gd_chat_voice_take(gd_chat_voice_t *v, const char *contact, bool keep, size_t *len, int64_t *ms) {
    uint8_t *data = NULL;
    pthread_mutex_lock(&v->mu);
    if (v->contact[0] && strcmp(v->contact, contact) == 0) {
        if (v->recording) close_mic(v);
        if (keep && v->packets >= PACKETS_MIN) {
            data = v->data;
            v->data = NULL;
            *len = v->len;
            *ms = (int64_t)v->packets * 20;
        }
        forget_recording(v);
    }
    pthread_mutex_unlock(&v->mu);
    return data;
}

bool gd_chat_voice_play(gd_chat_voice_t *v, const char *message, uint8_t *data, size_t len) {
    pthread_mutex_lock(&v->mu);
    forget_playing(v);
    v->dec = gd_voice_decoder_new();
    if (v->dec) {
        snprintf(v->message, sizeof(v->message), "%s", message);
        v->sound = data;
        v->sound_len = len;
        v->tail = TAIL_TICKS;
        v->seq = 0;
        gd_walkie_sound_listen(v->speaker, true);
        pthread_cond_signal(&v->cond);
    } else {
        free(data);
    }
    const bool ok = v->dec != NULL;
    pthread_mutex_unlock(&v->mu);
    return ok;
}

void gd_chat_voice_stop(gd_chat_voice_t *v, const char *message) {
    pthread_mutex_lock(&v->mu);
    if (v->message[0] && (!message || strcmp(v->message, message) == 0)) forget_playing(v);
    pthread_mutex_unlock(&v->mu);
}

void gd_chat_voice_walkie(gd_chat_voice_t *v, bool recording, bool talking) {
    atomic_store(&v->walkie_records, recording);
    atomic_store(&v->walkie_talks, talking);
}

void gd_chat_voice_json(gd_chat_voice_t *v, tr_jb_t *jb) {
    pthread_mutex_lock(&v->mu);
    tr_jb_key(jb, "recording");
    if (v->contact[0]) {
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", v->contact);
        tr_jb_kv_uint(jb, "ms", v->packets * 20);
        tr_jb_kv_int(jb, "level", v->recording ? gd_walkie_sound_level(v->mic) : 0);
        tr_jb_obj_end(jb);
    } else {
        tr_jb_null(jb);
    }
    tr_jb_key(jb, "playing");
    if (v->message[0]) {
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "message", v->message);
        tr_jb_kv_uint(jb, "ms", v->played * 20);
        tr_jb_obj_end(jb);
    } else {
        tr_jb_null(jb);
    }
    pthread_mutex_unlock(&v->mu);
}
