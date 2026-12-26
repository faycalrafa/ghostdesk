#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Opus for the walkie-talkie: 16 kHz, mono, 20 ms. libopus is loaded when it is first needed and
 * is not linked against; without it everything here says no and the sound stays PCM. */

#define GD_VOICE_FRAMES 320 /* samples of one block */
#define GD_VOICE_MAX 400    /* the longest packet, in bytes */

typedef struct gd_voice_enc gd_voice_enc_t;
typedef struct gd_voice_dec gd_voice_dec_t;

bool gd_voice_available(void);
/* NULL without the library. Free takes NULL. */
gd_voice_enc_t *gd_voice_encoder_new(void);
void gd_voice_encoder_free(gd_voice_enc_t *enc);
gd_voice_dec_t *gd_voice_decoder_new(void);
void gd_voice_decoder_free(gd_voice_dec_t *dec);
/* The bytes written to `out`; 0 on error. */
int gd_voice_encode(gd_voice_enc_t *enc, const int16_t block[GD_VOICE_FRAMES], uint8_t *out, size_t cap);
/* False when the packet does not hold exactly one block. */
bool gd_voice_decode(gd_voice_dec_t *dec, const uint8_t *data, size_t len, int16_t block[GD_VOICE_FRAMES]);
/* For tests: as if the library were missing. */
void gd_voice_test_off(bool off);
