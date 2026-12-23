#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "tray/tr_tray_sni.h"

#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#ifdef TAILREMOTE_HAS_SDBUS
#include <systemd/sd-bus.h>

#define SNI_PATH "/StatusNotifierItem"
#define MENU_PATH "/MenuBar"
#define SNI_IFACE "org.kde.StatusNotifierItem"
#define MENU_IFACE "com.canonical.dbusmenu"

struct gd_tray {
    gd_tray_cfg_t cfg;
    sd_bus *bus;
    sd_bus_slot *sni_slot;
    sd_bus_slot *menu_slot;
    sd_bus_slot *watch_slot;
    pthread_t thread;
    atomic_bool stop;
    int wake_fd;
    char unique_name[128];
};

static int sni_get_str(sd_bus *bus, const char *path, const char *iface,
                       const char *prop, sd_bus_message *reply, void *ud, sd_bus_error *err) {
    (void)bus; (void)path; (void)iface; (void)ud; (void)err;
    if (strcmp(prop, "Category") == 0) return sd_bus_message_append(reply, "s", "ApplicationStatus");
    if (strcmp(prop, "Id") == 0) return sd_bus_message_append(reply, "s", "ghostdesk");
    if (strcmp(prop, "Title") == 0) return sd_bus_message_append(reply, "s", "GhostDesk");
    if (strcmp(prop, "Status") == 0) return sd_bus_message_append(reply, "s", "Active");
    if (strcmp(prop, "IconName") == 0) return sd_bus_message_append(reply, "s", "ghostdesk-tray");
    if (strcmp(prop, "OverlayIconName") == 0) return sd_bus_message_append(reply, "s", "");
    if (strcmp(prop, "AttentionIconName") == 0) return sd_bus_message_append(reply, "s", "");
    if (strcmp(prop, "IconThemePath") == 0) {
        const char *home = getenv("HOME");
        if (home && home[0]) {
            static char user_dir[512];
            char probe[600];
            if (snprintf(user_dir, sizeof(user_dir), "%s/.local/share/icons/hicolor/scalable/apps", home) < (int)sizeof(user_dir) &&
                snprintf(probe, sizeof(probe), "%s/ghostdesk-tray.svg", user_dir) < (int)sizeof(probe) &&
                access(probe, R_OK) == 0) {
                return sd_bus_message_append(reply, "s", user_dir);
            }
        }
        return sd_bus_message_append(reply, "s", "/usr/share/icons/hicolor/scalable/apps");
    }
    return sd_bus_message_append(reply, "s", "");
}

static int sni_get_bool(sd_bus *bus, const char *path, const char *iface,
                        const char *prop, sd_bus_message *reply, void *ud, sd_bus_error *err) {
    (void)bus; (void)path; (void)iface; (void)prop; (void)ud; (void)err;
    return sd_bus_message_append(reply, "b", 0);
}

static int sni_get_u32(sd_bus *bus, const char *path, const char *iface,
                       const char *prop, sd_bus_message *reply, void *ud, sd_bus_error *err) {
    (void)bus; (void)path; (void)iface; (void)prop; (void)ud; (void)err;
    return sd_bus_message_append(reply, "u", 0u);
}

static int sni_get_menu(sd_bus *bus, const char *path, const char *iface,
                        const char *prop, sd_bus_message *reply, void *ud, sd_bus_error *err) {
    (void)bus; (void)path; (void)iface; (void)prop; (void)ud; (void)err;
    return sd_bus_message_append(reply, "o", MENU_PATH);
}

static int sni_get_tooltip(sd_bus *bus, const char *path, const char *iface,
                           const char *prop, sd_bus_message *reply, void *ud, sd_bus_error *err) {
    (void)bus; (void)path; (void)iface; (void)prop; (void)ud; (void)err;
    return sd_bus_message_append(reply, "(sa(iiay)ss)", "ghostdesk-tray", 0,
                                 "GhostDesk", "Remote desktop host running");
}

static int sni_activate(sd_bus_message *m, void *ud, sd_bus_error *err) {
    (void)err;
    gd_tray_t *t = (gd_tray_t *)ud;
    if (t && t->cfg.on_open_panel) t->cfg.on_open_panel(t->cfg.userdata);
    return sd_bus_reply_method_return(m, "");
}

static int sni_secondary_activate(sd_bus_message *m, void *ud, sd_bus_error *err) {
    (void)err;
    gd_tray_t *t = (gd_tray_t *)ud;
    if (t && t->cfg.on_copy_code) t->cfg.on_copy_code(t->cfg.userdata);
    return sd_bus_reply_method_return(m, "");
}

static int sni_noop(sd_bus_message *m, void *ud, sd_bus_error *err) {
    (void)ud; (void)err;
    return sd_bus_reply_method_return(m, "");
}

static const sd_bus_vtable k_sni_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("Category", "s", sni_get_str, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Id", "s", sni_get_str, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Title", "s", sni_get_str, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("Status", "s", sni_get_str, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("WindowId", "u", sni_get_u32, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("IconName", "s", sni_get_str, 0, SD_BUS_VTABLE_PROPERTY_EMITS_CHANGE),
    SD_BUS_PROPERTY("OverlayIconName", "s", sni_get_str, 0, 0),
    SD_BUS_PROPERTY("AttentionIconName", "s", sni_get_str, 0, 0),
    SD_BUS_PROPERTY("IconThemePath", "s", sni_get_str, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("ItemIsMenu", "b", sni_get_bool, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Menu", "o", sni_get_menu, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("ToolTip", "(sa(iiay)ss)", sni_get_tooltip, 0, 0),
    SD_BUS_METHOD("Activate", "ii", "", sni_activate, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SecondaryActivate", "ii", "", sni_secondary_activate, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ContextMenu", "ii", "", sni_activate, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Scroll", "is", "", sni_noop, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

static int menu_append_item(sd_bus_message *reply, int32_t id, const char *label, const char *type) {
    int r = sd_bus_message_open_container(reply, 'v', "(ia{sv}av)");
    if (r < 0) return r;
    r = sd_bus_message_open_container(reply, 'r', "ia{sv}av");
    if (r < 0) return r;
    r = sd_bus_message_append(reply, "i", id);
    if (r < 0) return r;
    if (type && strcmp(type, "separator") == 0) {
        r = sd_bus_message_append(reply, "a{sv}", 1, "type", "s", "separator");
    } else {
        r = sd_bus_message_append(reply, "a{sv}", 2, "label", "s", label, "enabled", "b", 1);
    }
    if (r < 0) return r;
    r = sd_bus_message_append(reply, "av", 0);
    if (r < 0) return r;
    r = sd_bus_message_close_container(reply);
    if (r < 0) return r;
    return sd_bus_message_close_container(reply);
}

static int menu_get_layout(sd_bus_message *m, void *ud, sd_bus_error *err) {
    (void)ud; (void)err;
    sd_bus_message *reply = NULL;
    int r = sd_bus_message_new_method_return(m, &reply);
    if (r < 0) return r;
    r = sd_bus_message_append(reply, "u", 1u);
    if (r < 0) goto done;
    r = sd_bus_message_open_container(reply, 'r', "ia{sv}av");
    if (r < 0) goto done;
    r = sd_bus_message_append(reply, "ia{sv}", 0, 1, "children-display", "s", "submenu");
    if (r < 0) goto done;
    r = sd_bus_message_open_container(reply, 'a', "v");
    if (r < 0) goto done;
    (void)menu_append_item(reply, 1, "Open GhostDesk", NULL);
    (void)menu_append_item(reply, 2, "Copy Session Code", NULL);
    (void)menu_append_item(reply, 3, "Check for Updates", NULL);
    (void)menu_append_item(reply, 4, "", "separator");
    (void)menu_append_item(reply, 5, "Stop GhostDesk", NULL);
    (void)sd_bus_message_close_container(reply);
    (void)sd_bus_message_close_container(reply);
    r = sd_bus_send(sd_bus_message_get_bus(m), reply, NULL);
done:
    sd_bus_message_unref(reply);
    return r;
}

static int menu_event(sd_bus_message *m, void *ud, sd_bus_error *err) {
    (void)err;
    gd_tray_t *t = (gd_tray_t *)ud;
    int32_t id = 0;
    const char *ev_id = NULL;
    if (sd_bus_message_read(m, "is", &id, &ev_id) >= 0 && ev_id && strcmp(ev_id, "clicked") == 0) {
        if (id == 1 && t->cfg.on_open_panel) t->cfg.on_open_panel(t->cfg.userdata);
        else if (id == 2 && t->cfg.on_copy_code) t->cfg.on_copy_code(t->cfg.userdata);
        else if (id == 3 && t->cfg.on_check_updates) t->cfg.on_check_updates(t->cfg.userdata);
        else if (id == 5 && t->cfg.on_stop_host) t->cfg.on_stop_host(t->cfg.userdata);
    }
    return sd_bus_reply_method_return(m, "");
}

static int menu_about_to_show(sd_bus_message *m, void *ud, sd_bus_error *err) {
    (void)ud; (void)err;
    return sd_bus_reply_method_return(m, "b", 0);
}

static int menu_get_u32(sd_bus *bus, const char *path, const char *iface,
                        const char *prop, sd_bus_message *reply, void *ud, sd_bus_error *err) {
    (void)bus; (void)path; (void)iface; (void)prop; (void)ud; (void)err;
    return sd_bus_message_append(reply, "u", 3u);
}

static int menu_get_str(sd_bus *bus, const char *path, const char *iface,
                        const char *prop, sd_bus_message *reply, void *ud, sd_bus_error *err) {
    (void)bus; (void)path; (void)iface; (void)prop; (void)ud; (void)err;
    return sd_bus_message_append(reply, "s", "normal");
}

static const sd_bus_vtable k_menu_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("Version", "u", menu_get_u32, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("TextDirection", "s", menu_get_str, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("Status", "s", menu_get_str, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_METHOD("GetLayout", "iias", "u(ia{sv}av)", menu_get_layout, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Event", "isvu", "", menu_event, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("AboutToShow", "i", "b", menu_about_to_show, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_VTABLE_END
};

static void register_with_watcher(gd_tray_t *t) {
    if (!t || !t->bus || !t->unique_name[0]) return;
    sd_bus_error err = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = NULL;
    (void)sd_bus_call_method(t->bus,
                             "org.kde.StatusNotifierWatcher",
                             "/StatusNotifierWatcher",
                             "org.kde.StatusNotifierWatcher",
                             "RegisterStatusNotifierItem",
                             &err, &reply, "s", t->unique_name);
    sd_bus_error_free(&err);
    if (reply) sd_bus_message_unref(reply);
}

static int on_name_owner_changed(sd_bus_message *m, void *ud, sd_bus_error *err) {
    (void)err;
    gd_tray_t *t = (gd_tray_t *)ud;
    const char *name = NULL, *old_o = NULL, *new_o = NULL;
    if (sd_bus_message_read(m, "sss", &name, &old_o, &new_o) >= 0 &&
        name && strcmp(name, "org.kde.StatusNotifierWatcher") == 0 &&
        new_o && new_o[0]) {
        register_with_watcher(t);
    }
    return 0;
}

static void *tray_thread_main(void *arg) {
    gd_tray_t *t = (gd_tray_t *)arg;
    register_with_watcher(t);
    while (!atomic_load(&t->stop)) {
        int r = sd_bus_process(t->bus, NULL);
        if (r < 0) break;
        if (r > 0) continue;
        int bus_fd = sd_bus_get_fd(t->bus);
        int events = sd_bus_get_events(t->bus);
        uint64_t usec = 0;
        (void)sd_bus_get_timeout(t->bus, &usec);
        int timeout_ms = 500;
        if (usec != UINT64_MAX && usec / 1000ULL < (uint64_t)timeout_ms) {
            timeout_ms = (int)(usec / 1000ULL);
        }
        struct pollfd pfds[2] = {
            { .fd = bus_fd, .events = (short)events, .revents = 0 },
            { .fd = t->wake_fd, .events = POLLIN, .revents = 0 },
        };
        (void)poll(pfds, 2, timeout_ms);
        if (pfds[1].revents & POLLIN) {
            uint64_t v = 0;
            ssize_t ign = read(t->wake_fd, &v, sizeof(v));
            (void)ign;
        }
    }
    return NULL;
}

gd_tray_t *gd_tray_start(const gd_tray_cfg_t *cfg) {
    if (!cfg) return NULL;
    gd_tray_t *t = (gd_tray_t *)calloc(1, sizeof(*t));
    if (!t) return NULL;
    t->cfg = *cfg;
    t->wake_fd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (t->wake_fd < 0) {
        free(t);
        return NULL;
    }
    if (sd_bus_open_user(&t->bus) < 0 || !t->bus) {
        close(t->wake_fd);
        free(t);
        return NULL;
    }
    const char *uname = NULL;
    if (sd_bus_get_unique_name(t->bus, &uname) >= 0 && uname) {
        snprintf(t->unique_name, sizeof(t->unique_name), "%s", uname);
    }
    if (sd_bus_add_object_vtable(t->bus, &t->sni_slot, SNI_PATH, SNI_IFACE, k_sni_vtable, t) < 0 ||
        sd_bus_add_object_vtable(t->bus, &t->menu_slot, MENU_PATH, MENU_IFACE, k_menu_vtable, t) < 0) {
        gd_tray_stop(t);
        return NULL;
    }
    (void)sd_bus_match_signal(t->bus, &t->watch_slot,
                              "org.freedesktop.DBus", "/org/freedesktop/DBus",
                              "org.freedesktop.DBus", "NameOwnerChanged",
                              on_name_owner_changed, t);
    if (pthread_create(&t->thread, NULL, tray_thread_main, t) != 0) {
        gd_tray_stop(t);
        return NULL;
    }
    return t;
}

void gd_tray_stop(gd_tray_t *t) {
    if (!t) return;
    atomic_store(&t->stop, true);
    if (t->wake_fd >= 0) {
        uint64_t one = 1;
        ssize_t ign = write(t->wake_fd, &one, sizeof(one));
        (void)ign;
    }
    if (t->thread) {
        pthread_join(t->thread, NULL);
        t->thread = 0;
    }
    if (t->watch_slot) sd_bus_slot_unref(t->watch_slot);
    if (t->menu_slot) sd_bus_slot_unref(t->menu_slot);
    if (t->sni_slot) sd_bus_slot_unref(t->sni_slot);
    if (t->bus) sd_bus_unref(t->bus);
    if (t->wake_fd >= 0) close(t->wake_fd);
    free(t);
}
#else
gd_tray_t *gd_tray_start(const gd_tray_cfg_t *cfg) { (void)cfg; return NULL; }
void gd_tray_stop(gd_tray_t *t) { (void)t; }
#endif
