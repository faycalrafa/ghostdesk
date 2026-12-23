#pragma once

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GD_DPMS_UNKNOWN = 0,
    GD_DPMS_ON = 1,
    GD_DPMS_OFF = 2,
} gd_dpms_state_t;

/* Return true when running inside KDE Plasma (XDG_CURRENT_DESKTOP contains KDE/Plasma). */
bool gd_power_is_kde(const char *xdg_current_desktop);

/* Build argv for KDE DPMS control (pure helper for unit tests). */
bool gd_power_kde_dpms_argv(bool on, const char *argv_out[4]);

/* Wake or blank physical monitors via KDE kscreen-doctor, Hyprland, or Sway. */
int gd_power_set_screen_dpms(bool on);

/* Return cached/queried physical screen power state. */
gd_dpms_state_t gd_power_get_screen_state(void);

/* Return string label ("on", "off", "unknown"). */
const char *gd_power_state_str(gd_dpms_state_t state);

/* Notify compositor activity on wake (D-Bus ScreenSaver.SimulateUserActivity). */
void gd_power_simulate_user_activity(void);

#ifdef __cplusplus
}
#endif
