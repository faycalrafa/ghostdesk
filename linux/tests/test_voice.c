/* Opus on a 440 Hz tone. Skipped when libopus is not installed. */

#undef NDEBUG
#include "services/gd_voice.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

#define BLOCKS 50 /* 1 s */

int main(void) {
    if (!gd_voice_available()) {
        assert(!gd_voice_encoder_new() && !gd_voice_decoder_new());
        puts("test_voice: skipped, libopus.so.0 is missing");
        return 0;
    }
    gd_voice_enc_t *enc = gd_voice_encoder_new();
    gd_voice_dec_t *dec = gd_voice_decoder_new();
    assert(enc && dec);
    int16_t in[GD_VOICE_FRAMES], out[GD_VOICE_FRAMES];
    uint8_t data[GD_VOICE_MAX + 1] = {0};
    double sent = 0, heard = 0;
    size_t bytes = 0;
    for (int b = 0; b < BLOCKS; ++b) {
        for (int i = 0; i < GD_VOICE_FRAMES; ++i) {
            in[i] = (int16_t)(10000 * sin(2 * 3.14159265358979 * 440 * (b * GD_VOICE_FRAMES + i) / 16000));
        }
        const int n = gd_voice_encode(enc, in, data, GD_VOICE_MAX);
        assert(n > 0 && n <= GD_VOICE_MAX);
        bytes += (size_t)n;
        assert(gd_voice_decode(dec, data, (size_t)n, out));
        for (int i = 0; i < GD_VOICE_FRAMES; ++i) {
            sent += (double)in[i] * in[i];
            heard += (double)out[i] * out[i];
        }
    }
    assert(sqrt(heard) >= sqrt(sent) / 2);
    assert(bytes / BLOCKS < 120);
    assert(!gd_voice_decode(dec, data, 0, out) && !gd_voice_decode(dec, data, GD_VOICE_MAX + 1, out));

    gd_voice_test_off(true);
    assert(!gd_voice_available() && !gd_voice_encoder_new() && !gd_voice_decoder_new());
    assert(!gd_voice_encode(enc, in, data, GD_VOICE_MAX));
    gd_voice_test_off(false);
    gd_voice_encoder_free(enc);
    gd_voice_decoder_free(dec);
    puts("test_voice: ok");
    return 0;
}
