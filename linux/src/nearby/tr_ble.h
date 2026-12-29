#pragma once

#include "tr_nearby_route.h"
#include "tr_nearby_tls.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Bluetooth LE discovery (B1) and L2CAP LE CoC transport (B2).
 * Name and device id are never broadcast in the BLE advertisement. */

#define TR_BLE_SERVICE_UUID "000b8e9e-40eb-476e-93cd-23d27e4d3d17"
#define TR_BLE_AD_LEN 10
#define TR_BLE_HINT_LEN 6
#define TR_BLE_KEY_LEN 32
#define TR_BLE_AD_VERSION 1

#define TR_BLE_FLAG_DESKTOP (1u << 0)
#define TR_BLE_FLAG_STRANGERS (1u << 1)
#define TR_BLE_FLAG_HOST (1u << 2)

#define TR_BLE_BDADDR_LE_PUBLIC 1
#define TR_BLE_BDADDR_LE_RANDOM 2
#define TR_BLE_RCVMTU 4096

typedef enum {
    TR_BLE_UNAVAILABLE = 0,
    TR_BLE_OFF = 1,
    TR_BLE_READY = 2,
} tr_ble_state_t;

typedef struct {
    uint8_t version;
    uint16_t psm;
    uint8_t flags;
    uint8_t hint[TR_BLE_HINT_LEN];
} tr_ble_ad_t;

typedef struct {
    uint8_t bdaddr[6]; /* LSB-first, matching Linux kernel sockaddr_l2.l2_bdaddr */
    uint8_t addr_type; /* TR_BLE_BDADDR_LE_PUBLIC or TR_BLE_BDADDR_LE_RANDOM */
    tr_ble_ad_t ad;
    bool present;
} tr_ble_peer_t;

/* ---- B1 hint & advertisement codec (tr_ble_hint.c) ---- */

/* Derives the 32-byte hint key via HKDF-SHA-256(ikm=secret, salt="", info="ghostdesk-ble-v1"). */
bool tr_ble_hint_key(const uint8_t *secret, size_t len, uint8_t out_key[TR_BLE_KEY_LEN]);

/* Computes the 6-byte hint for the hour bucket floor(unix_sec / 3600). */
bool tr_ble_hint_at(const uint8_t key[TR_BLE_KEY_LEN], uint64_t unix_sec,
                    uint8_t out_hint[TR_BLE_HINT_LEN]);

/* True if `hint` matches hour - 1, hour, or hour + 1 (constant-time compare). */
bool tr_ble_hint_matches(const uint8_t key[TR_BLE_KEY_LEN], uint64_t unix_sec,
                         const uint8_t hint[TR_BLE_HINT_LEN]);

/* Encodes [1 version][2 PSM BE][1 flags][6 hint]. */
bool tr_ble_ad_encode(const tr_ble_ad_t *ad, uint8_t out[TR_BLE_AD_LEN]);

/* Decodes a 10-byte service data payload; rejects wrong length or version. */
bool tr_ble_ad_decode(const uint8_t *data, size_t len, tr_ble_ad_t *out_ad);

/* B2 connect decision: account hint match OR (looking && TR_BLE_FLAG_STRANGERS). */
bool tr_ble_should_connect(bool has_key, const uint8_t key[TR_BLE_KEY_LEN], uint64_t unix_sec,
                           bool looking, const tr_ble_ad_t *ad);

/* ---- B2 L2CAP LE CoC sockets (tr_ble_l2cap.c) ---- */

/* True when getsockopt(BT_MODE) returned BT_MODE_LE_FLOWCTL (3) or option unsupported. */
bool tr_ble_mode_ok(int rc, int err, uint8_t mode);

/* Non-blocking L2CAP listener on PSM 0 (kernel assigns >= 0x80). Returns fd or -1. */
int tr_ble_l2cap_listen(uint16_t *out_psm);

/* Accepts one non-blocking client socket and fills `out_peer`. Returns fd or -1. */
int tr_ble_l2cap_accept(int listen_fd, tr_nearby_bt_addr_t *out_peer);

/* Note: tr_ble_connect() is declared in tr_nearby_tls.h and implemented strongly
 * in tr_ble_l2cap.c, overriding the weak stub in tr_nearby_tls.c. */

/* ---- Adapter state & injectable backend (tr_ble_bluez.c) ---- */

typedef struct tr_ble tr_ble_t;

typedef struct {
    void (*on_state)(void *user, tr_ble_state_t state);
    void (*on_peer)(void *user, const tr_ble_peer_t *peer);
} tr_ble_callbacks_t;

typedef struct {
    void *ctx;
    tr_ble_state_t (*open)(void *ctx, tr_ble_t *owner);
    void (*close)(void *ctx);
    bool (*set_powered)(void *ctx, bool on);
    bool (*update_ad)(void *ctx, bool advertise, const uint8_t data[TR_BLE_AD_LEN]);
    bool (*set_scanning)(void *ctx, bool on);
} tr_ble_backend_t;

/* Starts with the platform BlueZ backend (or UNAVAILABLE when absent). */
tr_ble_t *tr_ble_start(const tr_ble_callbacks_t *cbs, void *user);

/* Starts with a caller-supplied backend (unit tests pass mocks or NULL). */
tr_ble_t *tr_ble_start_with_backend(const tr_ble_backend_t *backend,
                                    const tr_ble_callbacks_t *cbs, void *user);

void tr_ble_stop(tr_ble_t *b);
tr_ble_state_t tr_ble_state(tr_ble_t *b);
bool tr_ble_set_powered(tr_ble_t *b, bool on);
bool tr_ble_update(tr_ble_t *b, bool advertise, uint16_t psm, uint8_t flags,
                   const uint8_t hint[TR_BLE_HINT_LEN]);
bool tr_ble_set_scanning(tr_ble_t *b, bool on);

/* Called by backend implementations to report adapter/peer changes. */
void tr_ble_report_state(tr_ble_t *b, tr_ble_state_t state);
void tr_ble_report_peer(tr_ble_t *b, const tr_ble_peer_t *peer);
