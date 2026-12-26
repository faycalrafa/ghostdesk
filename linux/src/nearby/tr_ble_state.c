#include "tr_ble.h"

#include <pthread.h>
#include <stdlib.h>
#include <string.h>

struct tr_ble {
    pthread_mutex_t mu;
    tr_ble_backend_t backend;
    tr_ble_callbacks_t cbs;
    void *user;
    tr_ble_state_t state;
    bool has_backend;
};

static bool state_valid(tr_ble_state_t s) {
    return s == TR_BLE_UNAVAILABLE || s == TR_BLE_OFF || s == TR_BLE_READY;
}

void tr_ble_report_state(tr_ble_t *b, tr_ble_state_t state) {
    if (!b || !state_valid(state)) return;
    pthread_mutex_lock(&b->mu);
    bool changed = b->state != state;
    b->state = state;
    void (*cb)(void *, tr_ble_state_t) = changed ? b->cbs.on_state : NULL;
    void *user = b->user;
    pthread_mutex_unlock(&b->mu);
    if (cb) cb(user, state);
}

void tr_ble_report_peer(tr_ble_t *b, const tr_ble_peer_t *peer) {
    if (!b || !peer) return;
    pthread_mutex_lock(&b->mu);
    void (*cb)(void *, const tr_ble_peer_t *) = b->cbs.on_peer;
    void *user = b->user;
    pthread_mutex_unlock(&b->mu);
    if (cb) cb(user, peer);
}

tr_ble_t *tr_ble_start_with_backend(const tr_ble_backend_t *backend,
                                    const tr_ble_callbacks_t *cbs, void *user) {
    tr_ble_t *b = calloc(1, sizeof(*b));
    if (!b) return NULL;
    pthread_mutex_init(&b->mu, NULL);
    if (cbs) b->cbs = *cbs;
    b->user = user;
    b->state = TR_BLE_UNAVAILABLE;

    if (backend && backend->open) {
        b->backend = *backend;
        b->has_backend = true;
        tr_ble_state_t init = backend->open(backend->ctx, b);
        if (!state_valid(init)) init = TR_BLE_UNAVAILABLE;
        tr_ble_report_state(b, init);
    }
    return b;
}

void tr_ble_stop(tr_ble_t *b) {
    if (!b) return;
    if (b->has_backend && b->backend.close) b->backend.close(b->backend.ctx);
    pthread_mutex_destroy(&b->mu);
    free(b);
}

tr_ble_state_t tr_ble_state(tr_ble_t *b) {
    if (!b) return TR_BLE_UNAVAILABLE;
    pthread_mutex_lock(&b->mu);
    tr_ble_state_t s = b->state;
    pthread_mutex_unlock(&b->mu);
    return s;
}

bool tr_ble_set_powered(tr_ble_t *b, bool on) {
    if (!b || !b->has_backend || !b->backend.set_powered) return false;
    if (tr_ble_state(b) == TR_BLE_UNAVAILABLE) return false;
    return b->backend.set_powered(b->backend.ctx, on);
}

bool tr_ble_update(tr_ble_t *b, bool advertise, uint16_t psm, uint8_t flags,
                   const uint8_t hint[TR_BLE_HINT_LEN]) {
    if (!b || !b->has_backend || !b->backend.update_ad) return false;
    if (!advertise) return b->backend.update_ad(b->backend.ctx, false, NULL);
    if (!hint || psm == 0) return false;
    tr_ble_ad_t ad = {.version = TR_BLE_AD_VERSION, .psm = psm, .flags = flags};
    memcpy(ad.hint, hint, TR_BLE_HINT_LEN);
    uint8_t raw[TR_BLE_AD_LEN];
    if (!tr_ble_ad_encode(&ad, raw)) return false;
    return b->backend.update_ad(b->backend.ctx, true, raw);
}

bool tr_ble_set_scanning(tr_ble_t *b, bool on) {
    if (!b || !b->has_backend || !b->backend.set_scanning) return false;
    if (on && tr_ble_state(b) != TR_BLE_READY) return false;
    return b->backend.set_scanning(b->backend.ctx, on);
}
