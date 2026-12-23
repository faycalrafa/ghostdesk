#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "tr_kde_power.h"
#include "tr_proc.h"

#include <ctype.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#ifdef TAILREMOTE_HAS_SDBUS
#include <systemd/sd-bus.h>
#endif

static atomic_int g_last_dpms_state = GD_DPMS_UNKNOWN;

static bool str_contains_ci(const char *haystack, const char *needle) {
    if (!haystack || !needle || !needle[0]) return false;
    size_t nlen = strlen(needle);
    for (const char *p = haystack; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i])) {
            ++i;
        }
        if (i == nlen) return true;
    }
    return false;
}

bool gd_power_is_kde(const char *xdg_current_desktop) {
    return str_contains_ci(xdg_current_desktop, "kde") ||
           str_contains_ci(xdg_current_desktop, "plasma");
}

bool gd_power_kde_dpms_argv(bool on, const char *argv_out[4]) {
    if (!argv_out) return false;
    argv_out[0] = "kscreen-doctor";
    argv_out[1] = "--dpms";
    argv_out[2] = on ? "on" : "off";
    argv_out[3] = NULL;
    return true;
}

void gd_power_simulate_user_activity(void) {
#ifdef TAILREMOTE_HAS_SDBUS
    sd_bus *bus = NULL;
    if (sd_bus_open_user(&bus) < 0 || !bus) return;
    (void)sd_bus_set_method_call_timeout(bus, 500000ULL);
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    (void)sd_bus_call_method(bus,
                             "org.freedesktop.ScreenSaver",
                             "/org/freedesktop/ScreenSaver",
                             "org.freedesktop.ScreenSaver",
                             "SimulateUserActivity",
                             &err, &reply, "");
    sd_bus_error_free(&err);
    if (reply) sd_bus_message_unref(reply);
    sd_bus_unref(bus);
#endif
}

static int run_dpms_cmd(const char *const argv[]) {
    if (!argv || !argv[0] || !tr_proc_find_in_path(argv[0])) return -1;
    char *out = NULL;
    size_t out_len = 0;
    int ec = -1;
    int rc = tr_proc_capture(argv, 2000, 4096, true, &out, &out_len, &ec);
    free(out);
    return (rc == 0 && ec == 0) ? 0 : -1;
}

int gd_power_set_screen_dpms(bool on) {
    const char *desktop = getenv("XDG_CURRENT_DESKTOP");
    int rc = -1;

    if (gd_power_is_kde(desktop)) {
        const char *argv[4];
        gd_power_kde_dpms_argv(on, argv);
        rc = run_dpms_cmd(argv);
        if (on) gd_power_simulate_user_activity();
    } else if (getenv("SWAYSOCK")) {
        const char *argv[] = {"swaymsg", "output", "*", "power", on ? "on" : "off", NULL};
        rc = run_dpms_cmd(argv);
    } else if (getenv("HYPRLAND_INSTANCE_SIGNATURE")) {
        const char *argv[] = {"hyprctl", "dispatch", "dpms", on ? "on" : "off", NULL};
        rc = run_dpms_cmd(argv);
    } else if (tr_proc_find_in_path("kscreen-doctor")) {
        const char *argv[4];
        gd_power_kde_dpms_argv(on, argv);
        rc = run_dpms_cmd(argv);
        if (on) gd_power_simulate_user_activity();
    }

    if (rc == 0) {
        atomic_store(&g_last_dpms_state, on ? GD_DPMS_ON : GD_DPMS_OFF);
    }
    return rc;
}

gd_dpms_state_t gd_power_get_screen_state(void) {
    return (gd_dpms_state_t)atomic_load(&g_last_dpms_state);
}

const char *gd_power_state_str(gd_dpms_state_t state) {
    switch (state) {
        case GD_DPMS_ON: return "on";
        case GD_DPMS_OFF: return "off";
        default: return "unknown";
    }
}
