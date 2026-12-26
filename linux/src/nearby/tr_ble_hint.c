#include "tr_ble.h"

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <string.h>

static const char TR_BLE_HKDF_INFO[] = "ghostdesk-ble-v1";

bool tr_ble_hint_key(const uint8_t *secret, size_t len, uint8_t out_key[TR_BLE_KEY_LEN]) {
    if (!out_key || (!secret && len > 0)) return false;

    /* RFC 5869 Extract: salt="" is equivalent to HashLen (32) zero bytes. */
    uint8_t zeros[TR_BLE_KEY_LEN] = {0};
    uint8_t prk[EVP_MAX_MD_SIZE];
    unsigned int prk_len = 0;
    if (!HMAC(EVP_sha256(), zeros, sizeof(zeros), secret, len, prk, &prk_len) ||
        prk_len != TR_BLE_KEY_LEN) {
        OPENSSL_cleanse(prk, sizeof(prk));
        return false;
    }

    /* RFC 5869 Expand for L=32 (single HMAC-SHA-256 block): info || 0x01. */
    const size_t info_len = sizeof(TR_BLE_HKDF_INFO) - 1;
    uint8_t expand_msg[sizeof(TR_BLE_HKDF_INFO)];
    memcpy(expand_msg, TR_BLE_HKDF_INFO, info_len);
    expand_msg[info_len] = 0x01;

    uint8_t okm[EVP_MAX_MD_SIZE];
    unsigned int okm_len = 0;
    bool ok = HMAC(EVP_sha256(), prk, prk_len, expand_msg, info_len + 1, okm, &okm_len) != NULL &&
              okm_len == TR_BLE_KEY_LEN;
    if (ok) memcpy(out_key, okm, TR_BLE_KEY_LEN);

    OPENSSL_cleanse(prk, sizeof(prk));
    OPENSSL_cleanse(okm, sizeof(okm));
    return ok;
}

static bool hint_for_hour(const uint8_t key[TR_BLE_KEY_LEN], uint64_t hour,
                          uint8_t out_hint[TR_BLE_HINT_LEN]) {
    uint8_t msg[8];
    for (int i = 0; i < 8; ++i) {
        msg[i] = (uint8_t)((hour >> ((7 - i) * 8)) & 0xFFu);
    }
    uint8_t mac[EVP_MAX_MD_SIZE];
    unsigned int mac_len = 0;
    if (!HMAC(EVP_sha256(), key, TR_BLE_KEY_LEN, msg, sizeof(msg), mac, &mac_len) ||
        mac_len < TR_BLE_HINT_LEN) {
        OPENSSL_cleanse(mac, sizeof(mac));
        return false;
    }
    memcpy(out_hint, mac, TR_BLE_HINT_LEN);
    OPENSSL_cleanse(mac, sizeof(mac));
    return true;
}

bool tr_ble_hint_at(const uint8_t key[TR_BLE_KEY_LEN], uint64_t unix_sec,
                    uint8_t out_hint[TR_BLE_HINT_LEN]) {
    if (!key || !out_hint) return false;
    return hint_for_hour(key, unix_sec / 3600u, out_hint);
}

bool tr_ble_hint_matches(const uint8_t key[TR_BLE_KEY_LEN], uint64_t unix_sec,
                         const uint8_t hint[TR_BLE_HINT_LEN]) {
    if (!key || !hint) return false;
    uint64_t hour = unix_sec / 3600u;
    uint8_t cand[TR_BLE_HINT_LEN];
    int match = 0;

    if (hint_for_hour(key, hour, cand) && CRYPTO_memcmp(cand, hint, TR_BLE_HINT_LEN) == 0) {
        match = 1;
    }
    if (hour > 0 && hint_for_hour(key, hour - 1u, cand) &&
        CRYPTO_memcmp(cand, hint, TR_BLE_HINT_LEN) == 0) {
        match = 1;
    }
    if (hour < UINT64_MAX && hint_for_hour(key, hour + 1u, cand) &&
        CRYPTO_memcmp(cand, hint, TR_BLE_HINT_LEN) == 0) {
        match = 1;
    }
    OPENSSL_cleanse(cand, sizeof(cand));
    return match != 0;
}

bool tr_ble_ad_encode(const tr_ble_ad_t *ad, uint8_t out[TR_BLE_AD_LEN]) {
    if (!ad || !out || ad->version != TR_BLE_AD_VERSION) return false;
    out[0] = ad->version;
    out[1] = (uint8_t)((ad->psm >> 8) & 0xFFu);
    out[2] = (uint8_t)(ad->psm & 0xFFu);
    out[3] = ad->flags;
    memcpy(out + 4, ad->hint, TR_BLE_HINT_LEN);
    return true;
}

bool tr_ble_ad_decode(const uint8_t *data, size_t len, tr_ble_ad_t *out_ad) {
    if (!data || !out_ad || len != TR_BLE_AD_LEN) return false;
    if (data[0] != TR_BLE_AD_VERSION) return false;
    out_ad->version = data[0];
    out_ad->psm = (uint16_t)(((uint16_t)data[1] << 8) | (uint16_t)data[2]);
    out_ad->flags = data[3];
    memcpy(out_ad->hint, data + 4, TR_BLE_HINT_LEN);
    return true;
}

bool tr_ble_should_connect(bool has_key, const uint8_t key[TR_BLE_KEY_LEN], uint64_t unix_sec,
                           bool looking, const tr_ble_ad_t *ad) {
    if (!ad) return false;
    if (has_key && key && tr_ble_hint_matches(key, unix_sec, ad->hint)) return true;
    return looking && (ad->flags & TR_BLE_FLAG_STRANGERS) != 0;
}
