#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* A jitter buffer for 20 ms blocks of S16 sound. No clock and no thread of its own: the caller
 * gives the time, and locks if push and pull come from two threads. */

#define GD_JITTER_BLOCK_MAX 1920 /* 20 ms of 48 kHz stereo, in samples */
#define GD_JITTER_BLOCK_MS 20
#define GD_JITTER_MIN_MS 60
#define GD_JITTER_MAX_MS 200

typedef struct gd_jitter gd_jitter_t;

/* `block` is the samples of one block, all channels: 1 to GD_JITTER_BLOCK_MAX. */
gd_jitter_t *gd_jitter_new(size_t block);
void gd_jitter_free(gd_jitter_t *j);
/* Takes one block. Late and double blocks are dropped. */
void gd_jitter_push(gd_jitter_t *j, uint16_t seq, const int16_t *samples, uint64_t now_ms);
/* Gives the next block, once every 20 ms. False when it is silence. */
bool gd_jitter_pull(gd_jitter_t *j, int16_t *out, uint64_t now_ms);
/* The delay it aims for now. */
int gd_jitter_delay_ms(const gd_jitter_t *j);
