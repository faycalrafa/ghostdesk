#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct gd_tray gd_tray_t;

typedef struct {
    uint16_t host_port;
    void (*on_open_panel)(void *userdata);
    void (*on_copy_code)(void *userdata);
    void (*on_check_updates)(void *userdata);
    void (*on_stop_host)(void *userdata);
    void *userdata;
} gd_tray_cfg_t;

/* Start the KDE/Ubuntu StatusNotifierItem (SNI) system tray icon thread. */
gd_tray_t *gd_tray_start(const gd_tray_cfg_t *cfg);

/* Stop and unregister the tray icon cleanly. */
void gd_tray_stop(gd_tray_t *tray);

#ifdef __cplusplus
}
#endif
