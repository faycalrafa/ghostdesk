#pragma once

#include "tr_ble.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TR_BLE_BLUEZ_BUS "org.bluez"
#define TR_BLE_BLUEZ_ADV_MGR_IFACE "org.bluez.LEAdvertisingManager1"
#define TR_BLE_BLUEZ_ADV_IFACE "org.bluez.LEAdvertisement1"
#define TR_BLE_ADV_PATH "/org/ghostdesk/ble/ad0"

/* Retry delay in ms for RegisterAdvertisement: 30 s, 2 min, 10 min, 30 min. */
int64_t tr_ble_adv_wait_ms(unsigned step);

#ifdef GHOSTDESK_HAS_SDBUS
#include <systemd/sd-bus.h>

typedef struct {
    bool registered;
    uint8_t live_ad[TR_BLE_AD_LEN];
    sd_bus_slot *call;
    int64_t after_ms;
    unsigned wait_step;
    bool (*on_bus_rc)(void *ctx, int rc);
    void *cb_ctx;
} tr_ble_adv_t;

extern const sd_bus_vtable tr_ble_adv_vtable[];
void tr_ble_adv_cancel(tr_ble_adv_t *adv);
int tr_ble_adv_unregister(sd_bus *bus, const char *adapter, tr_ble_adv_t *adv);
void tr_ble_adv_sync(sd_bus *bus, const char *adapter, tr_ble_adv_t *adv,
                     bool want, bool dirty, const uint8_t data[TR_BLE_AD_LEN], int64_t now);
size_t tr_ble_adv_encoded_len(void);
#endif
