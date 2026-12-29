#include "tr_ble_bluez_adv.h"

#include <string.h>
#include <time.h>

static const int64_t k_adv_waits_ms[] = {30000, 120000, 600000, 1800000};

int64_t tr_ble_adv_wait_ms(unsigned step) {
    return k_adv_waits_ms[step < 4 ? step : 3];
}

#ifdef GHOSTDESK_HAS_SDBUS

static int64_t adv_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void adv_fail(tr_ble_adv_t *adv, int64_t now, int rc) {
    adv->registered = false;
    adv->after_ms = now + tr_ble_adv_wait_ms(adv->wait_step);
    if (adv->wait_step < 3) adv->wait_step++;
    if (adv->on_bus_rc) (void)adv->on_bus_rc(adv->cb_ctx, rc);
}

static int on_adv_reply(sd_bus_message *m, void *ud, sd_bus_error *err) {
    tr_ble_adv_t *adv = ud;
    adv->call = sd_bus_slot_unref(adv->call);
    if (sd_bus_message_is_method_error(m, NULL) || (err && sd_bus_error_is_set(err))) {
        int eno = m ? sd_bus_message_get_errno(m) : 0;
        if (eno == 0 && err) eno = sd_bus_error_get_errno(err);
        adv_fail(adv, adv_now_ms(), eno > 0 ? -eno : 0);
    } else {
        adv->registered = true;
        adv->wait_step = 0;
        adv->after_ms = 0;
        if (adv->on_bus_rc) (void)adv->on_bus_rc(adv->cb_ctx, 0);
    }
    return 0;
}

static int adv_release(sd_bus_message *m, void *ud, sd_bus_error *err) {
    (void)err;
    ((tr_ble_adv_t *)ud)->registered = false;
    return sd_bus_reply_method_return(m, "");
}

static int adv_get_type(sd_bus *b, const char *p, const char *i, const char *pr,
                        sd_bus_message *r, void *ud, sd_bus_error *e) {
    (void)b; (void)p; (void)i; (void)pr; (void)ud; (void)e;
    return sd_bus_message_append(r, "s", "peripheral");
}

static int adv_get_service_data(sd_bus *b, const char *p, const char *i, const char *pr,
                                sd_bus_message *rep, void *ud, sd_bus_error *e) {
    (void)b; (void)p; (void)i; (void)pr; (void)e;
    tr_ble_adv_t *adv = ud;
    int r = sd_bus_message_open_container(rep, 'a', "{sv}");
    if (r >= 0) r = sd_bus_message_open_container(rep, 'e', "sv");
    if (r >= 0) r = sd_bus_message_append(rep, "s", TR_BLE_SERVICE_UUID);
    if (r >= 0) r = sd_bus_message_open_container(rep, 'v', "ay");
    if (r >= 0) r = sd_bus_message_append_array(rep, 'y', adv->live_ad, TR_BLE_AD_LEN);
    if (r >= 0) r = sd_bus_message_close_container(rep);
    if (r >= 0) r = sd_bus_message_close_container(rep);
    if (r >= 0) r = sd_bus_message_close_container(rep);
    return r;
}

/* 31 bytes fit; the service data names the service */
const sd_bus_vtable tr_ble_adv_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_METHOD("Release", "", "", adv_release, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_PROPERTY("Type", "s", adv_get_type, 0, SD_BUS_VTABLE_PROPERTY_CONST),
    SD_BUS_PROPERTY("ServiceData", "a{sv}", adv_get_service_data, 0, 0),
    SD_BUS_VTABLE_END,
};

void tr_ble_adv_cancel(tr_ble_adv_t *adv) {
    adv->call = sd_bus_slot_unref(adv->call);
}

int tr_ble_adv_unregister(sd_bus *bus, const char *adapter, tr_ble_adv_t *adv) {
    if (!bus || !adv || !adv->registered || !adapter || !adapter[0]) return 0;
    int rc = sd_bus_call_method(bus, TR_BLE_BLUEZ_BUS, adapter, TR_BLE_BLUEZ_ADV_MGR_IFACE,
                                "UnregisterAdvertisement", NULL, NULL, "o", TR_BLE_ADV_PATH);
    adv->registered = false;
    return rc;
}

void tr_ble_adv_sync(sd_bus *bus, const char *adapter, tr_ble_adv_t *adv,
                     bool want, bool dirty, const uint8_t data[TR_BLE_AD_LEN], int64_t now) {
    if (!want || !adapter[0]) {
        tr_ble_adv_cancel(adv);
        if (adapter[0] && adv->registered) {
            int rc = tr_ble_adv_unregister(bus, adapter, adv);
            if (adv->on_bus_rc) (void)adv->on_bus_rc(adv->cb_ctx, rc);
        }
        return;
    }
    if (dirty || memcmp(adv->live_ad, data, TR_BLE_AD_LEN) != 0) {
        tr_ble_adv_cancel(adv);
        if (adv->registered) {
            int rc = tr_ble_adv_unregister(bus, adapter, adv);
            if (adv->on_bus_rc && adv->on_bus_rc(adv->cb_ctx, rc)) return;
        }
        memcpy(adv->live_ad, data, TR_BLE_AD_LEN);
        adv->after_ms = 0;
    }
    if (adv->registered || adv->call || now < adv->after_ms) return;
    int rc = sd_bus_call_method_async(bus, &adv->call, TR_BLE_BLUEZ_BUS, adapter,
                                      TR_BLE_BLUEZ_ADV_MGR_IFACE, "RegisterAdvertisement",
                                      on_adv_reply, adv, "oa{sv}", TR_BLE_ADV_PATH, 0);
    if (rc < 0) {
        tr_ble_adv_cancel(adv);
        adv_fail(adv, now, rc);
    }
}

size_t tr_ble_adv_encoded_len(void) {
    size_t len = 3 + 2 + 16 + TR_BLE_AD_LEN;
    for (const sd_bus_vtable *v = tr_ble_adv_vtable; v->type != _SD_BUS_VTABLE_END; ++v) {
        if (v->type == _SD_BUS_VTABLE_PROPERTY && v->x.property.member &&
            strcmp(v->x.property.member, "ServiceUUIDs") == 0) {
            len += 2 + 16;
        }
    }
    return len;
}

#endif
