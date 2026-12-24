#include "tr_game_presets.h"

#include <string.h>
#include <strings.h>

bool gd_preset_parse(const char *raw, gd_stream_preset_t *out) {
    if (!raw || !raw[0] || !out) return false;
    if (strcasecmp(raw, "game_720p60") == 0 || strcasecmp(raw, "720p60") == 0 ||
        strcasecmp(raw, "game60") == 0) {
        *out = GD_PRESET_GAME_720P60;
        return true;
    }
    if (strcasecmp(raw, "game_720p30") == 0 || strcasecmp(raw, "720p30") == 0 ||
        strcasecmp(raw, "game30") == 0) {
        *out = GD_PRESET_GAME_720P30;
        return true;
    }
    if (strcasecmp(raw, "saver") == 0 || strcasecmp(raw, "data_saver") == 0 ||
        strcasecmp(raw, "low") == 0) {
        *out = GD_PRESET_SAVER;
        return true;
    }
    if (strcasecmp(raw, "native") == 0 || strcasecmp(raw, "desktop") == 0 ||
        strcasecmp(raw, "auto") == 0) {
        *out = GD_PRESET_NATIVE;
        return true;
    }
    return false;
}

gd_preset_params_t gd_preset_params(gd_stream_preset_t preset) {
    switch (preset) {
        case GD_PRESET_GAME_720P60:
            return (gd_preset_params_t){
                .id = GD_PRESET_GAME_720P60,
                .key = "game_720p60",
                .max_width = 1280U,
                .max_height = 720U,
                .fps = 60,
                .max_bitrate_bps = 7000000U,
                .fast_start = true,
                .prefer_low_latency = true,
            };
        case GD_PRESET_GAME_720P30:
            return (gd_preset_params_t){
                .id = GD_PRESET_GAME_720P30,
                .key = "game_720p30",
                .max_width = 1280U,
                .max_height = 720U,
                .fps = 30,
                .max_bitrate_bps = 4000000U,
                .fast_start = true,
                .prefer_low_latency = true,
            };
        case GD_PRESET_SAVER:
            return (gd_preset_params_t){
                .id = GD_PRESET_SAVER,
                .key = "saver",
                .max_width = 1280U,
                .max_height = 720U,
                .fps = 30,
                .max_bitrate_bps = 2500000U,
                .fast_start = true,
                .prefer_low_latency = true,
            };
        case GD_PRESET_NATIVE:
        default:
            return (gd_preset_params_t){
                .id = GD_PRESET_NATIVE,
                .key = "native",
                .max_width = 0U,
                .max_height = 0U,
                .fps = 60,
                .max_bitrate_bps = 50000000U,
                .fast_start = false,
                .prefer_low_latency = false,
            };
    }
}

const char *gd_preset_key(gd_stream_preset_t preset) {
    return gd_preset_params(preset).key;
}

bool gd_preset_is_steady(gd_stream_preset_t preset) {
    return preset == GD_PRESET_GAME_720P60 || preset == GD_PRESET_GAME_720P30;
}

void gd_preset_apply_limits(gd_stream_preset_t preset,
                            uint32_t *io_max_w,
                            uint32_t *io_max_h,
                            int *io_fps,
                            uint32_t *io_max_bps,
                            bool *io_fast_start) {
    gd_preset_params_t p = gd_preset_params(preset);
    if (p.max_width > 0U && p.max_height > 0U) {
        if (io_max_w && (*io_max_w == 0U || *io_max_w > p.max_width)) *io_max_w = p.max_width;
        if (io_max_h && (*io_max_h == 0U || *io_max_h > p.max_height)) *io_max_h = p.max_height;
    }
    if (io_fps && (preset != GD_PRESET_NATIVE)) {
        *io_fps = p.fps;
    }
    if (io_max_bps && (*io_max_bps == 0U || *io_max_bps > p.max_bitrate_bps)) {
        *io_max_bps = p.max_bitrate_bps;
    }
    if (io_fast_start && p.fast_start) {
        *io_fast_start = true;
    }
}

uint32_t gd_sw_thread_count_for_cpus(long online_cpus) {
    if (online_cpus <= 2) return (online_cpus <= 1) ? 1U : 2U;
    long half = online_cpus / 2;
    if (half < 2) return 2U;
    if (half > 6) return 6U;
    return (uint32_t)half;
}
