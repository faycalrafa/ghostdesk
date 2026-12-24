#include "session/tr_game_presets.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "FAIL: %s (%s:%d)\n", #expr, __FILE__, __LINE__); \
        return 1; \
    } \
} while (0)

int main(void) {
    gd_stream_preset_t p = GD_PRESET_NATIVE;

    CHECK(gd_preset_parse("game_720p60", &p) && p == GD_PRESET_GAME_720P60);
    CHECK(gd_preset_parse("720p60", &p) && p == GD_PRESET_GAME_720P60);
    CHECK(gd_preset_parse("game_720p30", &p) && p == GD_PRESET_GAME_720P30);
    CHECK(gd_preset_parse("720p30", &p) && p == GD_PRESET_GAME_720P30);
    CHECK(gd_preset_parse("saver", &p) && p == GD_PRESET_SAVER);
    CHECK(gd_preset_parse("native", &p) && p == GD_PRESET_NATIVE);
    CHECK(!gd_preset_parse("invalid_mode", &p));

    uint32_t w = 1920, h = 1080, bps = 25000000;
    int fps = 60;
    bool fast = false;
    gd_preset_apply_limits(GD_PRESET_GAME_720P60, &w, &h, &fps, &bps, &fast);
    CHECK(w == 1280 && h == 720 && fps == 60 && bps == 7000000 && fast == true);

    w = 0; h = 0; bps = 0; fps = 120; fast = false;
    gd_preset_apply_limits(GD_PRESET_GAME_720P30, &w, &h, &fps, &bps, &fast);
    CHECK(w == 1280 && h == 720 && fps == 30 && bps == 4000000 && fast == true);

    CHECK(gd_sw_thread_count_for_cpus(1) == 1);
    CHECK(gd_sw_thread_count_for_cpus(2) == 2);
    CHECK(gd_sw_thread_count_for_cpus(4) == 2);
    CHECK(gd_sw_thread_count_for_cpus(12) == 6);
    CHECK(gd_sw_thread_count_for_cpus(32) == 6);

    CHECK(strcmp(gd_preset_key(GD_PRESET_GAME_720P60), "game_720p60") == 0);
    CHECK(gd_preset_is_steady(GD_PRESET_GAME_720P60));
    CHECK(gd_preset_is_steady(GD_PRESET_GAME_720P30));
    CHECK(!gd_preset_is_steady(GD_PRESET_SAVER));
    CHECK(!gd_preset_is_steady(GD_PRESET_NATIVE));
    CHECK(!gd_preset_parse(NULL, &p));
    printf("test_game_presets: PASS\n");
    return 0;
}
