#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    GD_SESSION_OPEN_PHYSICAL = 0,
    GD_SESSION_OPEN_VIRTUAL_PRIVACY = 1,
    GD_SESSION_NEW_ISOLATED = 2,
} gd_session_mode_t;

typedef struct {
    gd_session_mode_t mode;
    bool isolated_running;
    pid_t isolated_pid;
    char isolated_socket[96];
    char last_error[160];
} gd_session_state_t;

/* Parse mode string ("open_physical", "open", "open_virtual_privacy", "virtual", "new_isolated", "new"). */
bool gd_session_mode_parse(const char *raw, gd_session_mode_t *out);

/* Return canonical string name for mode. */
const char *gd_session_mode_str(gd_session_mode_t mode);

/* Get current session state snapshot. */
void gd_session_get_state(gd_session_state_t *out);

/*
 * Switch session mode:
 *  - open_physical: wake physical screen DPMS, stop isolated session if running.
 *  - open_virtual_privacy: blank physical monitor (screen-off privacy mode) and
 *    use virtual display inside the open desktop session.
 *  - new_isolated: launch an isolated headless Wayland session (kwin_wayland --virtual
 *    or sway/labwc fallback) on its own private WAYLAND_DISPLAY socket.
 */
int gd_session_set_mode(gd_session_mode_t mode, int width, int height,
                        char *err_out, size_t err_cap);

/* Terminate the isolated headless Wayland session if running. */
void gd_session_stop_isolated(void);

#ifdef __cplusplus
}
#endif
