#include "tr_ble.h"
#include "tr_ble_bluez_adv.h"

#ifdef GHOSTDESK_HAS_SDBUS
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/eventfd.h>
#include <systemd/sd-bus.h>
#include <time.h>
#include <unistd.h>

#define BLUEZ_BUS TR_BLE_BLUEZ_BUS
#define BLUEZ_ADAPTER_IFACE "org.bluez.Adapter1"
#define BLUEZ_ADV_IFACE TR_BLE_BLUEZ_ADV_IFACE
#define BLUEZ_DEV_IFACE "org.bluez.Device1"
#define DBUS_OBJMGR_IFACE "org.freedesktop.DBus.ObjectManager"
#define DBUS_PROPS_IFACE "org.freedesktop.DBus.Properties"
#define BLUEZ_DEVS_MAX 64
#define BUS_CALL_TIMEOUT_USEC (3 * 1000000ULL)
#define BUS_PAUSE_MS (5 * 60 * 1000)

typedef struct {
    bool used, reported;
    char path[128];
    uint8_t bdaddr[6], addr_type;
} bz_dev_t;

typedef struct {
    tr_ble_t *owner;
    sd_bus *bus;
    sd_bus_slot *adv_slot, *prop_slot, *add_slot, *rem_slot;
    pthread_t thread;
    bool started;
    int wake_fd;
    atomic_bool stop;
    pthread_mutex_t mu;
    pthread_cond_t init_cv;
    bool init_done;
    tr_ble_state_t init_state;
    bool want_power_cmd, want_power_val, want_ad, ad_dirty, want_scan;
    uint8_t ad_bytes[TR_BLE_AD_LEN];
    /* BlueZ worker thread only: */
    char adapter[128];
    bool powered, scanning, worker_want_ad;
    tr_ble_adv_t adv;
    int64_t bus_pause_until_ms;
    unsigned bus_errs;
    bz_dev_t devs[BLUEZ_DEVS_MAX];
} bz_ctx_t;

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void wake(int fd) {
    uint64_t one = 1;
    (void)!write(fd, &one, sizeof(one));
}

static bool parse_bdaddr(const char *s, uint8_t out[6]) {
    unsigned int b[6];
    if (!s || sscanf(s, "%2x:%2x:%2x:%2x:%2x:%2x", &b[5], &b[4], &b[3], &b[2], &b[1], &b[0]) != 6)
        return false;
    for (int i = 0; i < 6; ++i) out[i] = (uint8_t)b[i];
    return true;
}

static bz_dev_t *find_dev(bz_ctx_t *c, const char *path, bool create) {
    bz_dev_t *empty = NULL;
    for (size_t i = 0; i < BLUEZ_DEVS_MAX; ++i) {
        if (c->devs[i].used && strcmp(c->devs[i].path, path) == 0) return &c->devs[i];
        if (!c->devs[i].used && !empty) empty = &c->devs[i];
    }
    if (!create || !empty) return NULL;
    *empty = (bz_dev_t){.used = true, .addr_type = TR_BLE_BDADDR_LE_PUBLIC};
    snprintf(empty->path, sizeof(empty->path), "%s", path);
    return empty;
}

static void read_service_data(sd_bus_message *m, bool *got_ad, tr_ble_ad_t *out_ad) {
    if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return;
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char *uuid = NULL;
        const void *ptr = NULL;
        size_t len = 0;
        if (sd_bus_message_read(m, "s", &uuid) >= 0 && uuid &&
            strcasecmp(uuid, TR_BLE_SERVICE_UUID) == 0 && sd_bus_message_enter_container(m, 'v', "ay") >= 0) {
            if (sd_bus_message_read_array(m, 'y', &ptr, &len) >= 0 && tr_ble_ad_decode(ptr, len, out_ad))
                *got_ad = true;
            sd_bus_message_exit_container(m);
        } else (void)sd_bus_message_skip(m, "v");
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
}

static void parse_device_props(bz_ctx_t *c, const char *path, sd_bus_message *m) {
    if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return;
    bool got_addr = false, got_type = false, got_ad = false;
    uint8_t addr[6] = {0}, addr_type = TR_BLE_BDADDR_LE_PUBLIC;
    tr_ble_ad_t ad = {0};
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char *key = NULL, *s = NULL;
        if (sd_bus_message_read(m, "s", &key) < 0 || !key) { sd_bus_message_exit_container(m); break; }
        if (strcmp(key, "Address") == 0)
            got_addr = sd_bus_message_read(m, "v", "s", &s) >= 0 && parse_bdaddr(s, addr);
        else if (strcmp(key, "AddressType") == 0 && sd_bus_message_read(m, "v", "s", &s) >= 0 && s) {
            addr_type = strcmp(s, "random") == 0 ? TR_BLE_BDADDR_LE_RANDOM : TR_BLE_BDADDR_LE_PUBLIC;
            got_type = true;
        } else if (strcmp(key, "ServiceData") == 0 && sd_bus_message_enter_container(m, 'v', "a{sv}") >= 0) {
            read_service_data(m, &got_ad, &ad);
            sd_bus_message_exit_container(m);
        } else (void)sd_bus_message_skip(m, "v");
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    bz_dev_t *d = find_dev(c, path, got_ad);
    if (!d) return;
    if (got_addr) memcpy(d->bdaddr, addr, 6);
    if (got_type) d->addr_type = addr_type;
    if (got_ad) {
        d->reported = true;
        tr_ble_peer_t peer = {.addr_type = d->addr_type, .ad = ad, .present = true};
        memcpy(peer.bdaddr, d->bdaddr, 6);
        tr_ble_report_peer(c->owner, &peer);
    }
}

static void parse_adapter_props(bz_ctx_t *c, sd_bus_message *m) {
    if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0) return;
    while (sd_bus_message_enter_container(m, 'e', "sv") > 0) {
        const char *key = NULL;
        int val = 0;
        if (sd_bus_message_read(m, "s", &key) < 0 || !key) { sd_bus_message_exit_container(m); break; }
        if (strcmp(key, "Powered") == 0 && sd_bus_message_read(m, "v", "b", &val) >= 0) {
            c->powered = val != 0;
            tr_ble_report_state(c->owner, c->powered ? TR_BLE_READY : TR_BLE_OFF);
        } else (void)sd_bus_message_skip(m, "v");
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
}

static int on_props_changed(sd_bus_message *m, void *ud, sd_bus_error *err) {
    (void)err; bz_ctx_t *c = ud;
    const char *path = sd_bus_message_get_path(m), *iface = NULL;
    if (!path || sd_bus_message_read(m, "s", &iface) < 0 || !iface) return 0;
    if (strcmp(iface, BLUEZ_ADAPTER_IFACE) == 0 && strcmp(path, c->adapter) == 0) parse_adapter_props(c, m);
    else if (strcmp(iface, BLUEZ_DEV_IFACE) == 0) parse_device_props(c, path, m);
    return 0;
}

static int on_ifaces_added(sd_bus_message *m, void *ud, sd_bus_error *err) {
    (void)err; bz_ctx_t *c = ud; const char *path = NULL;
    if (sd_bus_message_read(m, "o", &path) < 0 || !path || sd_bus_message_enter_container(m, 'a', "{sa{sv}}") < 0) return 0;
    while (sd_bus_message_enter_container(m, 'e', "sa{sv}") > 0) {
        const char *iface = NULL;
        if (sd_bus_message_read(m, "s", &iface) >= 0 && iface && strcmp(iface, BLUEZ_DEV_IFACE) == 0) parse_device_props(c, path, m);
        else (void)sd_bus_message_skip(m, "a{sv}");
        sd_bus_message_exit_container(m);
    }
    sd_bus_message_exit_container(m);
    return 0;
}

static int on_ifaces_removed(sd_bus_message *m, void *ud, sd_bus_error *err) {
    (void)err; bz_ctx_t *c = ud; const char *path = NULL, *iface = NULL; bool dev_removed = false;
    if (sd_bus_message_read(m, "o", &path) < 0 || !path || sd_bus_message_enter_container(m, 'a', "s") < 0) return 0;
    while (sd_bus_message_read(m, "s", &iface) > 0)
        if (iface && strcmp(iface, BLUEZ_DEV_IFACE) == 0) dev_removed = true;
    sd_bus_message_exit_container(m);
    bz_dev_t *d = dev_removed ? find_dev(c, path, false) : NULL;
    if (d && d->reported) {
        tr_ble_peer_t peer = {.addr_type = d->addr_type, .present = false};
        memcpy(peer.bdaddr, d->bdaddr, 6);
        tr_ble_report_peer(c->owner, &peer);
    }
    if (d) d->used = false;
    return 0;
}

static bool note_bus_rc(void *ud, int rc) {
    bz_ctx_t *c = ud;
    if (rc != -ETIMEDOUT && rc != -ECONNRESET && rc != -ENOTCONN) {
        c->bus_errs = 0;
        return c->bus_pause_until_ms > 0;
    }
    if (++c->bus_errs < 2) return false;
    c->bus_errs = 0;
    c->bus_pause_until_ms = now_ms() + BUS_PAUSE_MS;
    tr_ble_adv_cancel(&c->adv);
    c->adv.registered = c->scanning = c->powered = false;
    tr_ble_report_state(c->owner, TR_BLE_OFF);
    return true;
}

static void scan_stop(bz_ctx_t *c) {
    if (c->bus_pause_until_ms > 0 || !c->scanning || !c->adapter[0]) return;
    int rc = sd_bus_call_method(c->bus, BLUEZ_BUS, c->adapter, BLUEZ_ADAPTER_IFACE,
                                "StopDiscovery", NULL, NULL, "");
    c->scanning = false;
    (void)note_bus_rc(c, rc);
}

static bool find_adapter(bz_ctx_t *c) {
    sd_bus_message *reply = NULL;
    if (sd_bus_call_method(c->bus, BLUEZ_BUS, "/", DBUS_OBJMGR_IFACE,
                           "GetManagedObjects", NULL, &reply, "") < 0) return false;
    bool found = false;
    if (sd_bus_message_enter_container(reply, 'a', "{oa{sa{sv}}}") >= 0) {
        while (!found && sd_bus_message_enter_container(reply, 'e', "oa{sa{sv}}") > 0) {
            const char *path = NULL;
            if (sd_bus_message_read(reply, "o", &path) >= 0 && path &&
                sd_bus_message_enter_container(reply, 'a', "{sa{sv}}") >= 0) {
                while (sd_bus_message_enter_container(reply, 'e', "sa{sv}") > 0) {
                    const char *iface = NULL;
                    if (sd_bus_message_read(reply, "s", &iface) >= 0 && iface &&
                        strcmp(iface, BLUEZ_ADAPTER_IFACE) == 0 && !found) {
                        found = true; snprintf(c->adapter, sizeof(c->adapter), "%s", path);
                        parse_adapter_props(c, reply);
                    } else (void)sd_bus_message_skip(reply, "a{sv}");
                    sd_bus_message_exit_container(reply);
                }
                sd_bus_message_exit_container(reply);
            }
            sd_bus_message_exit_container(reply);
        }
        sd_bus_message_exit_container(reply);
    }
    sd_bus_message_unref(reply);
    return found;
}

static void sync_commands(bz_ctx_t *c) {
    if (atomic_load(&c->stop)) return;
    int64_t now = now_ms();
    if (c->bus_pause_until_ms > 0) {
        if (now < c->bus_pause_until_ms) return;
        c->bus_pause_until_ms = 0;
        if (!find_adapter(c)) {
            c->bus_pause_until_ms = now_ms() + BUS_PAUSE_MS;
            return;
        }
        now = now_ms();
    }
    pthread_mutex_lock(&c->mu);
    bool do_power = c->want_power_cmd, power_val = c->want_power_val;
    bool want_ad = c->want_ad, ad_dirty = c->ad_dirty, want_scan = c->want_scan;
    uint8_t ad_bytes[TR_BLE_AD_LEN];
    memcpy(ad_bytes, c->ad_bytes, TR_BLE_AD_LEN);
    c->want_power_cmd = c->ad_dirty = false;
    pthread_mutex_unlock(&c->mu);
    c->worker_want_ad = want_ad;

    if (do_power && c->adapter[0] &&
        note_bus_rc(c, sd_bus_set_property(c->bus, BLUEZ_BUS, c->adapter, BLUEZ_ADAPTER_IFACE,
                                           "Powered", NULL, "b", power_val ? 1 : 0))) return;
    if (atomic_load(&c->stop)) return;
    if (!c->powered) {
        tr_ble_adv_sync(c->bus, c->adapter, &c->adv, false, false, ad_bytes, now);
        scan_stop(c);
        return;
    }
    tr_ble_adv_sync(c->bus, c->adapter, &c->adv, want_ad, ad_dirty, ad_bytes, now);
    if (c->bus_pause_until_ms > 0 || atomic_load(&c->stop)) return;
    if (want_scan && !c->scanning && c->adapter[0]) {
        sd_bus_message *req = NULL;
        if (sd_bus_message_new_method_call(c->bus, &req, BLUEZ_BUS, c->adapter,
                                           BLUEZ_ADAPTER_IFACE, "SetDiscoveryFilter") >= 0) {
            (void)sd_bus_message_append(req, "a{sv}", 1, "Transport", "s", "le");
            int rc = sd_bus_call(c->bus, req, 0, NULL, NULL);
            sd_bus_message_unref(req);
            if (note_bus_rc(c, rc) || atomic_load(&c->stop)) return;
        }
        int rc = sd_bus_call_method(c->bus, BLUEZ_BUS, c->adapter, BLUEZ_ADAPTER_IFACE,
                                    "StartDiscovery", NULL, NULL, "");
        if (rc >= 0) c->scanning = true;
        (void)note_bus_rc(c, rc);
    } else if (!want_scan && c->scanning) {
        scan_stop(c);
    }
}

static void finish_init(bz_ctx_t *c, tr_ble_state_t st) {
    pthread_mutex_lock(&c->mu);
    c->init_state = st;
    c->init_done = true;
    pthread_cond_signal(&c->init_cv);
    pthread_mutex_unlock(&c->mu);
}

static int min_wait_ms(int cur, int64_t until, int64_t now) {
    int64_t left = until - now;
    int wait = left <= 0 ? 0 : (left > INT_MAX ? INT_MAX : (int)left);
    return (cur < 0 || wait < cur) ? wait : cur;
}

static int poll_timeout_ms(bz_ctx_t *c) {
    int ms = -1;
    uint64_t usec = 0;
    if (sd_bus_get_timeout(c->bus, &usec) > 0 && usec != UINT64_MAX) {
        uint64_t t = (usec + 999) / 1000;
        ms = t > INT_MAX ? INT_MAX : (int)t;
    }
    int64_t now = now_ms();
    if (c->bus_pause_until_ms > 0) ms = min_wait_ms(ms, c->bus_pause_until_ms, now);
    else if (c->powered && c->worker_want_ad && !c->adv.registered && !c->adv.call &&
             c->adv.after_ms > 0) ms = min_wait_ms(ms, c->adv.after_ms, now);
    return ms;
}

static void *bz_main(void *arg) {
    bz_ctx_t *c = arg;
    c->adv.on_bus_rc = note_bus_rc;
    c->adv.cb_ctx = c;
    if (sd_bus_open_system(&c->bus) < 0) { finish_init(c, TR_BLE_UNAVAILABLE); return NULL; }
    (void)sd_bus_set_method_call_timeout(c->bus, BUS_CALL_TIMEOUT_USEC);
    if (!find_adapter(c)) {
        sd_bus_close_unref(c->bus);
        c->bus = NULL;
        finish_init(c, TR_BLE_UNAVAILABLE);
        return NULL;
    }
    (void)sd_bus_add_object_vtable(c->bus, &c->adv_slot, TR_BLE_ADV_PATH, BLUEZ_ADV_IFACE, tr_ble_adv_vtable, &c->adv);
    (void)sd_bus_match_signal(c->bus, &c->prop_slot, BLUEZ_BUS, NULL, DBUS_PROPS_IFACE, "PropertiesChanged", on_props_changed, c);
    (void)sd_bus_match_signal(c->bus, &c->add_slot, BLUEZ_BUS, "/", DBUS_OBJMGR_IFACE, "InterfacesAdded", on_ifaces_added, c);
    (void)sd_bus_match_signal(c->bus, &c->rem_slot, BLUEZ_BUS, "/", DBUS_OBJMGR_IFACE, "InterfacesRemoved", on_ifaces_removed, c);
    finish_init(c, c->powered ? TR_BLE_READY : TR_BLE_OFF);
    while (!atomic_load(&c->stop)) {
        sync_commands(c);
        while (sd_bus_process(c->bus, NULL) > 0) {}
        if (atomic_load(&c->stop)) break;
        struct pollfd p[2] = {
            {.fd = sd_bus_get_fd(c->bus), .events = (short)sd_bus_get_events(c->bus)},
            {.fd = c->wake_fd, .events = POLLIN},
        };
        (void)poll(p, 2, poll_timeout_ms(c));
        if (p[1].revents) { uint64_t drained = 0; (void)!read(c->wake_fd, &drained, sizeof(drained)); }
    }
    tr_ble_adv_cancel(&c->adv);
    sd_bus_slot_unref(c->adv_slot);
    sd_bus_slot_unref(c->prop_slot);
    sd_bus_slot_unref(c->add_slot);
    sd_bus_slot_unref(c->rem_slot);
    sd_bus_close_unref(c->bus);
    c->bus = NULL;
    return NULL;
}

static tr_ble_state_t bz_open(void *ctx, tr_ble_t *owner) {
    bz_ctx_t *c = ctx;
    c->owner = owner;
    c->wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (c->wake_fd < 0 || pthread_create(&c->thread, NULL, bz_main, c) != 0) return TR_BLE_UNAVAILABLE;
    c->started = true;
    struct timespec deadline;
    clock_gettime(CLOCK_MONOTONIC, &deadline);
    deadline.tv_sec += 7;
    pthread_mutex_lock(&c->mu);
    int wrc = 0;
    while (!c->init_done && wrc == 0) wrc = pthread_cond_timedwait(&c->init_cv, &c->mu, &deadline);
    tr_ble_state_t st = c->init_done ? c->init_state : TR_BLE_UNAVAILABLE;
    pthread_mutex_unlock(&c->mu);
    return st;
}

static void bz_close(void *ctx) {
    bz_ctx_t *c = ctx;
    if (c->started) {
        atomic_store(&c->stop, true);
        wake(c->wake_fd);
        pthread_join(c->thread, NULL);
    }
    if (c->wake_fd >= 0) close(c->wake_fd);
    pthread_cond_destroy(&c->init_cv);
    pthread_mutex_destroy(&c->mu);
    free(c);
}

static bool bz_set_powered(void *ctx, bool on) {
    bz_ctx_t *c = ctx; pthread_mutex_lock(&c->mu);
    c->want_power_cmd = true; c->want_power_val = on;
    pthread_mutex_unlock(&c->mu); wake(c->wake_fd); return true;
}

static bool bz_update_ad(void *ctx, bool advertise, const uint8_t data[TR_BLE_AD_LEN]) {
    bz_ctx_t *c = ctx; pthread_mutex_lock(&c->mu);
    c->want_ad = advertise;
    if (advertise && data) { memcpy(c->ad_bytes, data, TR_BLE_AD_LEN); c->ad_dirty = true; }
    pthread_mutex_unlock(&c->mu); wake(c->wake_fd); return true;
}

static bool bz_set_scanning(void *ctx, bool on) {
    bz_ctx_t *c = ctx; pthread_mutex_lock(&c->mu);
    c->want_scan = on;
    pthread_mutex_unlock(&c->mu); wake(c->wake_fd); return true;
}

tr_ble_t *tr_ble_start(const tr_ble_callbacks_t *cbs, void *user) {
    bz_ctx_t *c = calloc(1, sizeof(*c));
    if (!c) return NULL;
    c->wake_fd = -1;
    pthread_mutex_init(&c->mu, NULL);
    pthread_condattr_t cv_attr;
    pthread_condattr_init(&cv_attr);
    pthread_condattr_setclock(&cv_attr, CLOCK_MONOTONIC);
    pthread_cond_init(&c->init_cv, &cv_attr);
    pthread_condattr_destroy(&cv_attr);
    tr_ble_backend_t backend = {
        .ctx = c, .open = bz_open, .close = bz_close,
        .set_powered = bz_set_powered, .update_ad = bz_update_ad, .set_scanning = bz_set_scanning,
    };
    return tr_ble_start_with_backend(&backend, cbs, user);
}

#else

tr_ble_t *tr_ble_start(const tr_ble_callbacks_t *cbs, void *user) {
    return tr_ble_start_with_backend(NULL, cbs, user);
}

#endif
