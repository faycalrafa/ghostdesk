#include "services/gd_walkie.h"

#include "services/gd_audio_io.h"
#include "services/gd_jitter.h"

#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define CAPTURE_BLOCKS 10
#define TONE_MAX (GD_WALKIE_RATE / 4)
#define AMPLITUDE (32767 / 5) /* 20 % */

struct gd_walkie_sound {
    pthread_mutex_t mu; /* guards the streams, the jitter buffer and the tone */
    gd_audio_t *mic, *speaker;
    gd_jitter_t *jitter;
    int16_t tone[TONE_MAX];
    size_t tone_len, tone_at;

    pthread_mutex_t ring_mu; /* the only lock the recording callback takes */
    int16_t ring[CAPTURE_BLOCKS][GD_WALKIE_FRAMES];
    size_t head, used, filled; /* blocks, blocks, samples of the block being filled */
};

gd_walkie_sound_t *gd_walkie_sound_new(void) {
    gd_walkie_sound_t *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    pthread_mutex_init(&s->mu, NULL);
    pthread_mutex_init(&s->ring_mu, NULL);
    return s;
}

/* On the PipeWire thread. The oldest block goes when nobody takes them. */
static void on_samples(void *user, const int16_t *samples, size_t frames) {
    gd_walkie_sound_t *s = user;
    pthread_mutex_lock(&s->ring_mu);
    while (frames) {
        if (s->used == CAPTURE_BLOCKS) {
            s->head = (s->head + 1) % CAPTURE_BLOCKS;
            s->used--;
        }
        int16_t *block = s->ring[(s->head + s->used) % CAPTURE_BLOCKS];
        const size_t room = GD_WALKIE_FRAMES - s->filled, n = frames < room ? frames : room;
        memcpy(block + s->filled, samples, n * sizeof(int16_t));
        s->filled += n;
        samples += n;
        frames -= n;
        if (s->filled == GD_WALKIE_FRAMES) {
            s->filled = 0;
            s->used++;
        }
    }
    pthread_mutex_unlock(&s->ring_mu);
}

bool gd_walkie_sound_record(gd_walkie_sound_t *s, bool on) {
    bool ok = true;
    pthread_mutex_lock(&s->mu);
    if (on && !s->mic) {
        const gd_audio_config_t cfg = {.kind = GD_AUDIO_RECORD, .rate = GD_WALKIE_RATE, .channels = 1,
                                       .label = "Walkie-talkie", .on_samples = on_samples, .user = s};
        ok = (s->mic = gd_audio_open(&cfg)) != NULL;
    } else if (!on) {
        gd_audio_close(s->mic);
        s->mic = NULL;
        pthread_mutex_lock(&s->ring_mu);
        s->head = s->used = s->filled = 0;
        memset(s->ring, 0, sizeof(s->ring)); /* no voice stays behind */
        pthread_mutex_unlock(&s->ring_mu);
    }
    pthread_mutex_unlock(&s->mu);
    return ok;
}

bool gd_walkie_sound_captured(gd_walkie_sound_t *s, int16_t out[GD_WALKIE_FRAMES]) {
    pthread_mutex_lock(&s->ring_mu);
    const bool any = s->used > 0;
    if (any) {
        memcpy(out, s->ring[s->head], sizeof(s->ring[0]));
        s->head = (s->head + 1) % CAPTURE_BLOCKS;
        s->used--;
    }
    pthread_mutex_unlock(&s->ring_mu);
    return any;
}

static void fresh(gd_walkie_sound_t *s) {
    gd_jitter_free(s->jitter);
    s->jitter = s->speaker ? gd_jitter_new(GD_WALKIE_FRAMES) : NULL;
}

void gd_walkie_sound_fresh(gd_walkie_sound_t *s) {
    pthread_mutex_lock(&s->mu);
    fresh(s);
    pthread_mutex_unlock(&s->mu);
}

void gd_walkie_sound_listen(gd_walkie_sound_t *s, bool on) {
    pthread_mutex_lock(&s->mu);
    if (on && !s->speaker) {
        const gd_audio_config_t cfg = {.kind = GD_AUDIO_PLAY, .rate = GD_WALKIE_RATE, .channels = 1,
                                       .label = "Walkie-talkie", .user = s};
        s->speaker = gd_audio_open(&cfg);
        fresh(s);
    } else if (!on) {
        gd_audio_close(s->speaker);
        s->speaker = NULL;
        s->tone_len = s->tone_at = 0;
        fresh(s);
    }
    pthread_mutex_unlock(&s->mu);
}

void gd_walkie_sound_hear(gd_walkie_sound_t *s, uint16_t seq, const int16_t block[GD_WALKIE_FRAMES],
                          uint64_t now_ms) {
    pthread_mutex_lock(&s->mu);
    if (s->jitter) gd_jitter_push(s->jitter, seq, block, now_ms);
    pthread_mutex_unlock(&s->mu);
}

static void beep(gd_walkie_sound_t *s, int hz, int ms) {
    for (int i = 0; i < GD_WALKIE_RATE * ms / 1000 && s->tone_len < TONE_MAX; ++i) {
        s->tone[s->tone_len++] = (int16_t)(hz ? AMPLITUDE * sin(2 * 3.14159265358979 * hz * i / GD_WALKIE_RATE) : 0);
    }
}

void gd_walkie_sound_tone(gd_walkie_sound_t *s, gd_walkie_tone_t tone) {
    pthread_mutex_lock(&s->mu);
    s->tone_len = s->tone_at = 0;
    if (tone == GD_WALKIE_TONE_GO) {
        beep(s, 1200, 60);
        beep(s, 0, 40);
        beep(s, 1200, 60);
    } else if (tone == GD_WALKIE_TONE_OVER) {
        beep(s, 800, 100);
    } else {
        beep(s, 300, 200);
    }
    pthread_mutex_unlock(&s->mu);
}

void gd_walkie_sound_play(gd_walkie_sound_t *s, uint64_t now_ms) {
    pthread_mutex_lock(&s->mu);
    if (s->speaker && s->jitter) {
        int16_t out[GD_WALKIE_FRAMES] = {0};
        bool any = gd_jitter_pull(s->jitter, out, now_ms);
        if (!any) memset(out, 0, sizeof(out));
        for (size_t i = 0; i < GD_WALKIE_FRAMES && s->tone_at < s->tone_len; ++i, ++s->tone_at) {
            const int v = out[i] + s->tone[s->tone_at];
            out[i] = (int16_t)(v > INT16_MAX ? INT16_MAX : v < INT16_MIN ? INT16_MIN : v);
            any = true;
        }
        if (any) gd_audio_write(s->speaker, out, GD_WALKIE_FRAMES);
    }
    pthread_mutex_unlock(&s->mu);
}

int gd_walkie_sound_level(gd_walkie_sound_t *s) {
    pthread_mutex_lock(&s->mu);
    const int level = gd_audio_level(s->mic ? s->mic : s->speaker);
    pthread_mutex_unlock(&s->mu);
    return level;
}

void gd_walkie_sound_free(gd_walkie_sound_t *s) {
    if (!s) return;
    (void)gd_walkie_sound_record(s, false);
    gd_walkie_sound_listen(s, false);
    pthread_mutex_destroy(&s->mu);
    pthread_mutex_destroy(&s->ring_mu);
    free(s);
}
