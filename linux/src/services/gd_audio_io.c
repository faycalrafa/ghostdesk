#include "services/gd_audio_io.h"

#ifdef GHOSTDESK_HAS_PIPEWIRE

#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct gd_audio {
    gd_audio_config_t cfg;
    struct pw_core *core; /* one connection each, so a restarted PipeWire is found again */
    struct pw_stream *stream;
    struct spa_hook hook;
    atomic_int level;

    pthread_mutex_t mu; /* the ring */
    int16_t *ring;
    size_t cap, head, used; /* frames */
};

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static struct pw_thread_loop *g_loop;
static struct pw_context *g_context;

/* The thread and context, made at first use and kept until the process ends. */
static bool engine_start(void) {
    pthread_mutex_lock(&g_mu);
    if (!g_loop) {
        pw_init(NULL, NULL);
        struct pw_thread_loop *loop = pw_thread_loop_new("gd-sound", NULL);
        struct pw_context *context = loop ? pw_context_new(pw_thread_loop_get_loop(loop), NULL, 0) : NULL;
        if (context && pw_thread_loop_start(loop) == 0) {
            g_loop = loop;
            g_context = context;
        } else {
            if (context) pw_context_destroy(context);
            if (loop) pw_thread_loop_destroy(loop);
        }
    }
    const bool ok = g_loop != NULL;
    pthread_mutex_unlock(&g_mu);
    return ok;
}

static bool is_input(gd_audio_kind_t kind) { return kind == GD_AUDIO_RECORD || kind == GD_AUDIO_SINK; }

static void measure(gd_audio_t *a, const int16_t *s, size_t n) {
    int peak = 0;
    for (size_t i = 0; i < n; i++) {
        const int v = s[i] < 0 ? -(int)s[i] : s[i];
        if (v > peak) peak = v;
    }
    atomic_store(&a->level, peak * 100 / 32768);
}

static void take(gd_audio_t *a, struct spa_data *d, size_t stride) {
    const uint32_t offset = SPA_MIN(d->chunk->offset, d->maxsize);
    const uint32_t size = SPA_MIN(d->chunk->size, d->maxsize - offset);
    const int16_t *samples = (const int16_t *)((const uint8_t *)d->data + offset);
    const size_t frames = size / stride;
    if (frames == 0) return;
    measure(a, samples, frames * (size_t)a->cfg.channels);
    if (a->cfg.on_samples) a->cfg.on_samples(a->cfg.user, samples, frames);
}

static void give(gd_audio_t *a, struct spa_data *d, size_t stride, size_t frames) {
    const size_t channels = (size_t)a->cfg.channels;
    int16_t *out = d->data;
    pthread_mutex_lock(&a->mu);
    const size_t n = SPA_MIN(frames, a->used);
    for (size_t i = 0; i < n; i++) {
        memcpy(out + i * channels, a->ring + a->head * channels, stride);
        a->head = (a->head + 1) % a->cap;
    }
    a->used -= n;
    pthread_mutex_unlock(&a->mu);
    memset(out + n * channels, 0, (frames - n) * stride);
    measure(a, out, frames * channels);
    d->chunk->offset = 0;
    d->chunk->stride = (int32_t)stride;
    d->chunk->size = (uint32_t)(frames * stride);
}

static void on_process(void *userdata) {
    gd_audio_t *a = userdata;
    struct pw_buffer *b = pw_stream_dequeue_buffer(a->stream);
    if (!b) return;
    struct spa_data *d = b->buffer->n_datas ? &b->buffer->datas[0] : NULL;
    if (d && d->data && d->chunk) {
        const size_t stride = sizeof(int16_t) * (size_t)a->cfg.channels;
        if (is_input(a->cfg.kind)) {
            take(a, d, stride);
        } else {
            size_t frames = (size_t)a->cfg.rate / 50;
#if PW_CHECK_VERSION(0, 3, 49)
            if (b->requested) frames = (size_t)b->requested;
#endif
            give(a, d, stride, SPA_MIN(frames, d->maxsize / stride));
        }
    }
    pw_stream_queue_buffer(a->stream, b);
}

static const struct pw_stream_events k_events = {
    PW_VERSION_STREAM_EVENTS,
    .process = on_process,
};

static struct pw_properties *properties(const gd_audio_config_t *cfg) {
    const bool device = cfg->kind == GD_AUDIO_SINK || cfg->kind == GD_AUDIO_SOURCE;
    char name[192];
    snprintf(name, sizeof(name), "GhostDesk: %s", cfg->label ? cfg->label : "sound");
    for (char *p = name; *p; p++)
        if ((unsigned char)*p < 0x20) *p = ' ';
    struct pw_properties *props = pw_properties_new(
        PW_KEY_MEDIA_TYPE, "Audio",
        PW_KEY_APP_NAME, "GhostDesk",
        PW_KEY_NODE_DESCRIPTION, name,
        PW_KEY_MEDIA_NAME, name,
        NULL);
    if (!props) return NULL;
    pw_properties_setf(props, PW_KEY_NODE_LATENCY, "%d/%d", cfg->rate / 50, cfg->rate);
    if (device) {
        pw_properties_set(props, PW_KEY_NODE_NAME, name);
        pw_properties_set(props, PW_KEY_MEDIA_CLASS, cfg->kind == GD_AUDIO_SINK ? "Audio/Sink" : "Audio/Source");
        pw_properties_set(props, PW_KEY_NODE_VIRTUAL, "true");
    } else {
        pw_properties_set(props, PW_KEY_NODE_NAME, "ghostdesk");
        pw_properties_set(props, PW_KEY_MEDIA_CATEGORY, cfg->kind == GD_AUDIO_PLAY ? "Playback" : "Capture");
    }
    return props;
}

/* With the loop locked. */
static bool connect_stream(gd_audio_t *a) {
    a->core = pw_context_connect(g_context, NULL, 0);
    if (!a->core) return false;
    struct pw_properties *props = properties(&a->cfg);
    if (!props) return false;
    a->stream = pw_stream_new(a->core, "ghostdesk-sound", props); /* takes props */
    if (!a->stream) return false;
    pw_stream_add_listener(a->stream, &a->hook, &k_events, a);

    struct spa_audio_info_raw info = {0};
    info.format = SPA_AUDIO_FORMAT_S16_LE;
    info.rate = (uint32_t)a->cfg.rate;
    info.channels = (uint32_t)a->cfg.channels;
    info.position[0] = a->cfg.channels == 1 ? SPA_AUDIO_CHANNEL_MONO : SPA_AUDIO_CHANNEL_FL;
    if (a->cfg.channels == 2) info.position[1] = SPA_AUDIO_CHANNEL_FR;
    uint8_t pod[1024];
    struct spa_pod_builder builder = SPA_POD_BUILDER_INIT(pod, sizeof(pod));
    const struct spa_pod *params[1] = {spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &info)};

    unsigned flags = PW_STREAM_FLAG_MAP_BUFFERS;
    if (a->cfg.kind == GD_AUDIO_PLAY || a->cfg.kind == GD_AUDIO_RECORD) flags |= PW_STREAM_FLAG_AUTOCONNECT;
    return pw_stream_connect(a->stream, is_input(a->cfg.kind) ? PW_DIRECTION_INPUT : PW_DIRECTION_OUTPUT,
                             PW_ID_ANY, (enum pw_stream_flags)flags, params, 1) >= 0;
}

gd_audio_t *gd_audio_open(const gd_audio_config_t *cfg) {
    if (!cfg || cfg->kind > GD_AUDIO_SOURCE || cfg->rate < 8000 || cfg->rate > 192000
        || cfg->channels < 1 || cfg->channels > 2 || !engine_start())
        return NULL;
    gd_audio_t *a = calloc(1, sizeof(*a));
    if (!a) return NULL;
    a->cfg = *cfg;
    pthread_mutex_init(&a->mu, NULL);
    if (!is_input(cfg->kind)) {
        a->cap = (size_t)cfg->rate / 5;
        a->ring = calloc(a->cap * (size_t)cfg->channels, sizeof(int16_t));
        if (!a->ring) {
            gd_audio_close(a);
            return NULL;
        }
    }
    pw_thread_loop_lock(g_loop);
    const bool ok = connect_stream(a);
    pw_thread_loop_unlock(g_loop);
    a->cfg.label = NULL; /* the caller's string; used only above */
    if (!ok) {
        gd_audio_close(a);
        return NULL;
    }
    return a;
}

void gd_audio_write(gd_audio_t *a, const int16_t *samples, size_t frames) {
    if (!a || !a->ring || !samples) return;
    const size_t channels = (size_t)a->cfg.channels;
    pthread_mutex_lock(&a->mu);
    for (size_t i = 0; i < frames; i++) {
        memcpy(a->ring + (a->head + a->used) % a->cap * channels, samples + i * channels,
               channels * sizeof(int16_t));
        if (a->used < a->cap) a->used++;
        else a->head = (a->head + 1) % a->cap;
    }
    pthread_mutex_unlock(&a->mu);
}

int gd_audio_level(const gd_audio_t *a) { return a ? atomic_load(&((gd_audio_t *)a)->level) : 0; }

void gd_audio_close(gd_audio_t *a) {
    if (!a) return;
    pw_thread_loop_lock(g_loop);
    if (a->stream) pw_stream_destroy(a->stream);
    if (a->core) pw_core_disconnect(a->core);
    pw_thread_loop_unlock(g_loop);
    pthread_mutex_destroy(&a->mu);
    free(a->ring);
    free(a);
}

#else /* built without PipeWire */

gd_audio_t *gd_audio_open(const gd_audio_config_t *cfg) {
    (void)cfg;
    return NULL;
}
void gd_audio_write(gd_audio_t *a, const int16_t *samples, size_t frames) {
    (void)a;
    (void)samples;
    (void)frames;
}
int gd_audio_level(const gd_audio_t *a) {
    (void)a;
    return 0;
}
void gd_audio_close(gd_audio_t *a) { (void)a; }

#endif
