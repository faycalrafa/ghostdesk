#include "gd_voice.h"

#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <string.h>

/* From opus_defines.h; the headers are not needed to build. */
#define APPLICATION_VOIP 2048
#define SET_BITRATE 4002
#define BITRATE 24000
#define RATE 16000

static struct {
    void *(*encoder_create)(int32_t rate, int channels, int application, int *error);
    int (*encoder_ctl)(void *st, int request, ...);
    void (*encoder_destroy)(void *st);
    int32_t (*encode)(void *st, const int16_t *pcm, int frames, unsigned char *data, int32_t max);
    void *(*decoder_create)(int32_t rate, int channels, int *error);
    void (*decoder_destroy)(void *st);
    int (*decode)(void *st, const unsigned char *data, int32_t len, int16_t *pcm, int frames, int fec);
} g_opus;

static pthread_once_t g_once = PTHREAD_ONCE_INIT;
static bool g_loaded;
static atomic_bool g_off;

static bool symbol(void *lib, const char *name, void *fn) {
    void *p = dlsym(lib, name);
    memcpy(fn, &p, sizeof(p));
    return p != NULL;
}

static void load(void) {
    void *lib = dlopen("libopus.so.0", RTLD_NOW | RTLD_LOCAL);
    if (!lib) return;
    g_loaded = symbol(lib, "opus_encoder_create", &g_opus.encoder_create)
        && symbol(lib, "opus_encoder_ctl", &g_opus.encoder_ctl)
        && symbol(lib, "opus_encoder_destroy", &g_opus.encoder_destroy)
        && symbol(lib, "opus_encode", &g_opus.encode)
        && symbol(lib, "opus_decoder_create", &g_opus.decoder_create)
        && symbol(lib, "opus_decoder_destroy", &g_opus.decoder_destroy)
        && symbol(lib, "opus_decode", &g_opus.decode);
    if (!g_loaded) dlclose(lib);
}

bool gd_voice_available(void) {
    (void)pthread_once(&g_once, load);
    return g_loaded && !atomic_load(&g_off);
}

void gd_voice_test_off(bool off) { atomic_store(&g_off, off); }

gd_voice_enc_t *gd_voice_encoder_new(void) {
    if (!gd_voice_available()) return NULL;
    int error = 0;
    void *st = g_opus.encoder_create(RATE, 1, APPLICATION_VOIP, &error);
    if (st && (error || g_opus.encoder_ctl(st, SET_BITRATE, (int32_t)BITRATE))) {
        g_opus.encoder_destroy(st);
        return NULL;
    }
    return st;
}

void gd_voice_encoder_free(gd_voice_enc_t *enc) {
    if (enc) g_opus.encoder_destroy(enc);
}

gd_voice_dec_t *gd_voice_decoder_new(void) {
    if (!gd_voice_available()) return NULL;
    int error = 0;
    void *st = g_opus.decoder_create(RATE, 1, &error);
    if (st && error) {
        g_opus.decoder_destroy(st);
        return NULL;
    }
    return st;
}

void gd_voice_decoder_free(gd_voice_dec_t *dec) {
    if (dec) g_opus.decoder_destroy(dec);
}

int gd_voice_encode(gd_voice_enc_t *enc, const int16_t block[GD_VOICE_FRAMES], uint8_t *out, size_t cap) {
    if (!enc || !gd_voice_available()) return 0;
    const int32_t n = g_opus.encode(enc, block, GD_VOICE_FRAMES, out, (int32_t)cap);
    return n > 0 ? n : 0;
}

bool gd_voice_decode(gd_voice_dec_t *dec, const uint8_t *data, size_t len, int16_t block[GD_VOICE_FRAMES]) {
    if (!dec || !data || !len || len > GD_VOICE_MAX || !gd_voice_available()) return false;
    return g_opus.decode(dec, data, (int32_t)len, block, GD_VOICE_FRAMES, 0) == GD_VOICE_FRAMES;
}
