#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GD_PRESET_NATIVE = 0,
    GD_PRESET_GAME_720P60 = 1,
    GD_PRESET_GAME_720P30 = 2,
    GD_PRESET_SAVER = 3,
} gd_stream_preset_t;

typedef struct {
    gd_stream_preset_t id;
    const char *key;
    uint32_t max_width;
    uint32_t max_height;
    int fps;
    uint32_t max_bitrate_bps;
    bool fast_start;
    bool prefer_low_latency;
} gd_preset_params_t;

/* Parse preset string ("game_720p60", "720p60", "game_720p30", "720p30", "saver", "native"). */
bool gd_preset_parse(const char *raw, gd_stream_preset_t *out);

/* Return canonical preset parameters. */
gd_preset_params_t gd_preset_params(gd_stream_preset_t preset);

/* Return canonical key name for a preset. */
const char *gd_preset_key(gd_stream_preset_t preset);

/* True for the presets that promise an exact frame rate. */
bool gd_preset_is_steady(gd_stream_preset_t preset);

/*
 * Apply preset defaults to offer limits without overriding explicit tighter caller caps
 * unless preset forces a gaming cap.
 */
void gd_preset_apply_limits(gd_stream_preset_t preset,
                            uint32_t *io_max_w,
                            uint32_t *io_max_h,
                            int *io_fps,
                            uint32_t *io_max_bps,
                            bool *io_fast_start);

/* Compute capped x264 software encoding thread count leaving cores free for games. */
uint32_t gd_sw_thread_count_for_cpus(long online_cpus);

#ifdef __cplusplus
}
#endif
