#include "session/tr_isolated_session.h"
#include "session/tr_kde_power.h"
#include "session/tr_session_lock.h"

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
    /* KDE detection and DPMS argv */
    CHECK(gd_power_is_kde("KDE"));
    CHECK(gd_power_is_kde("ubuntu:KDE:plasma"));
    CHECK(!gd_power_is_kde("GNOME"));
    CHECK(!gd_power_is_kde("Hyprland"));

    const char *argv[4] = {0};
    CHECK(gd_power_kde_dpms_argv(true, argv));
    CHECK(strcmp(argv[0], "kscreen-doctor") == 0);
    CHECK(strcmp(argv[1], "--dpms") == 0);
    CHECK(strcmp(argv[2], "on") == 0);
    CHECK(gd_power_kde_dpms_argv(false, argv));
    CHECK(strcmp(argv[2], "off") == 0);

    /* Session mode parsing */
    gd_session_mode_t m = GD_SESSION_OPEN_PHYSICAL;
    CHECK(gd_session_mode_parse("open_physical", &m) && m == GD_SESSION_OPEN_PHYSICAL);
    CHECK(gd_session_mode_parse("open_virtual_privacy", &m) && m == GD_SESSION_OPEN_VIRTUAL_PRIVACY);
    CHECK(gd_session_mode_parse("virtual", &m) && m == GD_SESSION_OPEN_VIRTUAL_PRIVACY);
    CHECK(gd_session_mode_parse("new_isolated", &m) && m == GD_SESSION_NEW_ISOLATED);
    CHECK(!gd_session_mode_parse("bogus", &m));

    /* Rate limiter */
    gd_unlock_limiter_t lim = {0};
    uint64_t t = 1000;
    for (int i = 0; i < 4; ++i) {
        CHECK(gd_unlock_limiter_check(&lim, t) == 0);
        gd_unlock_limiter_fail(&lim, t + (uint64_t)i * 1000);
    }
    CHECK(gd_unlock_limiter_check(&lim, t + 5000) == 0);
    gd_unlock_limiter_fail(&lim, t + 5000);
    CHECK(gd_unlock_limiter_check(&lim, t + 6000) > 0);
    gd_unlock_limiter_reset(&lim);
    CHECK(gd_unlock_limiter_check(&lim, t + 6000) == 0);

    /* Secure zero */
    char secret[16] = "topsecret";
    gd_secure_zero(secret, sizeof(secret));
    for (size_t i = 0; i < sizeof(secret); ++i) {
        CHECK(secret[i] == 0);
    }

    printf("test_session_control: PASS\n");
    return 0;
}
