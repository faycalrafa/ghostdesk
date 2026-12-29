#include "nearby/tr_ble.h"
#include "nearby/tr_ble_bluez_adv.h"
#include "tr_json.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define CHECK(cond)                                                                                \
    do {                                                                                           \
        if (!(cond)) {                                                                             \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                        \
            exit(1);                                                                               \
        }                                                                                          \
    } while (0)

static char *read_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    CHECK(f != NULL);
    CHECK(fseek(f, 0, SEEK_END) == 0);
    long sz = ftell(f);
    CHECK(sz > 0 && sz < 1024 * 1024);
    CHECK(fseek(f, 0, SEEK_SET) == 0);
    char *buf = malloc((size_t)sz + 1);
    CHECK(buf != NULL);
    CHECK(fread(buf, 1, (size_t)sz, f) == (size_t)sz);
    fclose(f);
    buf[sz] = '\0';
    *out_len = (size_t)sz;
    return buf;
}

static int hex_nibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static size_t hex_decode(const char *hex, uint8_t *out, size_t cap) {
    size_t len = strlen(hex);
    CHECK(len % 2 == 0);
    size_t n = len / 2;
    CHECK(n <= cap);
    for (size_t i = 0; i < n; ++i) {
        int hi = hex_nibble(hex[i * 2]);
        int lo = hex_nibble(hex[i * 2 + 1]);
        CHECK(hi >= 0 && lo >= 0);
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return n;
}

static void test_fixtures(void) {
    size_t len = 0;
    char *text = read_file(FIXTURES "/ble-hints.json", &len);
    tr_jv_t *root = tr_json_parse(text, len);
    CHECK(root != NULL);

    const char *uuid = tr_jv_str(tr_jv_get(root, "service_uuid"), "");
    CHECK(strcmp(uuid, TR_BLE_SERVICE_UUID) == 0);
    CHECK(tr_jv_i64(tr_jv_get(root, "version"), -1) == TR_BLE_AD_VERSION);
    CHECK(strcmp(tr_jv_str(tr_jv_get(root, "info"), ""), "ghostdesk-ble-v1") == 0);

    const tr_jv_t *hints = tr_jv_get(root, "hints");
    CHECK(tr_jv_is_arr(hints) && tr_jv_len(hints) >= 3);
    for (size_t i = 0; i < tr_jv_len(hints); ++i) {
        const tr_jv_t *item = tr_jv_at(hints, i);
        const char *secret = tr_jv_str(tr_jv_get(item, "secret"), NULL);
        int64_t ts = tr_jv_i64(tr_jv_get(item, "unix_sec"), -1);
        const char *exp_key_hex = tr_jv_str(tr_jv_get(item, "key"), NULL);
        const char *exp_hint_hex = tr_jv_str(tr_jv_get(item, "hint"), NULL);
        CHECK(secret && ts >= 0 && exp_key_hex && exp_hint_hex);

        uint8_t exp_key[TR_BLE_KEY_LEN], got_key[TR_BLE_KEY_LEN];
        uint8_t exp_hint[TR_BLE_HINT_LEN], got_hint[TR_BLE_HINT_LEN];
        CHECK(hex_decode(exp_key_hex, exp_key, sizeof(exp_key)) == TR_BLE_KEY_LEN);
        CHECK(hex_decode(exp_hint_hex, exp_hint, sizeof(exp_hint)) == TR_BLE_HINT_LEN);

        CHECK(tr_ble_hint_key((const uint8_t *)secret, strlen(secret), got_key));
        CHECK(memcmp(got_key, exp_key, TR_BLE_KEY_LEN) == 0);

        CHECK(tr_ble_hint_at(got_key, (uint64_t)ts, got_hint));
        CHECK(memcmp(got_hint, exp_hint, TR_BLE_HINT_LEN) == 0);
        CHECK(tr_ble_hint_matches(got_key, (uint64_t)ts, exp_hint));
    }

    const tr_jv_t *ads = tr_jv_get(root, "ads");
    CHECK(tr_jv_is_arr(ads) && tr_jv_len(ads) >= 3);
    for (size_t i = 0; i < tr_jv_len(ads); ++i) {
        const tr_jv_t *item = tr_jv_at(ads, i);
        bool valid = tr_jv_bool(tr_jv_get(item, "valid"), false);
        const char *raw_hex = tr_jv_str(tr_jv_get(item, "bytes"), NULL);
        CHECK(raw_hex != NULL);
        uint8_t raw[32];
        size_t raw_len = hex_decode(raw_hex, raw, sizeof(raw));

        tr_ble_ad_t dec = {0};
        if (!valid) {
            CHECK(!tr_ble_ad_decode(raw, raw_len, &dec));
            continue;
        }
        CHECK(raw_len == TR_BLE_AD_LEN);
        CHECK(tr_ble_ad_decode(raw, raw_len, &dec));
        CHECK(dec.version == (uint8_t)tr_jv_i64(tr_jv_get(item, "version"), -1));
        CHECK(dec.psm == (uint16_t)tr_jv_i64(tr_jv_get(item, "psm"), -1));
        CHECK(dec.flags == (uint8_t)tr_jv_i64(tr_jv_get(item, "flags"), -1));

        uint8_t exp_hint[TR_BLE_HINT_LEN];
        CHECK(hex_decode(tr_jv_str(tr_jv_get(item, "hint"), ""), exp_hint, sizeof(exp_hint)) ==
              TR_BLE_HINT_LEN);
        CHECK(memcmp(dec.hint, exp_hint, TR_BLE_HINT_LEN) == 0);

        uint8_t reenc[TR_BLE_AD_LEN];
        CHECK(tr_ble_ad_encode(&dec, reenc));
        CHECK(memcmp(reenc, raw, TR_BLE_AD_LEN) == 0);
    }

    tr_json_free(root);
    free(text);
}

static void test_window_and_policy(void) {
    const uint8_t secret[] = "test-account-secret";
    uint8_t key[TR_BLE_KEY_LEN];
    CHECK(tr_ble_hint_key(secret, sizeof(secret) - 1, key));

    /* Hour 0 boundary: no uint64 underflow on h - 1. */
    uint8_t h0[TR_BLE_HINT_LEN], h1[TR_BLE_HINT_LEN], h2[TR_BLE_HINT_LEN];
    CHECK(tr_ble_hint_at(key, 0, h0));
    CHECK(tr_ble_hint_at(key, 3599, h1));
    CHECK(memcmp(h0, h1, TR_BLE_HINT_LEN) == 0);
    CHECK(tr_ble_hint_at(key, 3600, h2));
    CHECK(memcmp(h0, h2, TR_BLE_HINT_LEN) != 0);
    CHECK(tr_ble_hint_matches(key, 0, h0));
    CHECK(tr_ble_hint_matches(key, 0, h2));
    CHECK(tr_ble_hint_matches(key, 3600, h0));

    uint64_t base = 100u * 3600u + 123u;
    uint8_t hm2[TR_BLE_HINT_LEN], hm1[TR_BLE_HINT_LEN], hc[TR_BLE_HINT_LEN];
    uint8_t hp1[TR_BLE_HINT_LEN], hp2[TR_BLE_HINT_LEN];
    CHECK(tr_ble_hint_at(key, base - 7200u, hm2));
    CHECK(tr_ble_hint_at(key, base - 3600u, hm1));
    CHECK(tr_ble_hint_at(key, base, hc));
    CHECK(tr_ble_hint_at(key, base + 3600u, hp1));
    CHECK(tr_ble_hint_at(key, base + 7200u, hp2));

    CHECK(tr_ble_hint_matches(key, base, hm1));
    CHECK(tr_ble_hint_matches(key, base, hc));
    CHECK(tr_ble_hint_matches(key, base, hp1));
    CHECK(!tr_ble_hint_matches(key, base, hm2));
    CHECK(!tr_ble_hint_matches(key, base, hp2));

    tr_ble_ad_t ad = {.version = TR_BLE_AD_VERSION, .psm = 0x0081, .flags = TR_BLE_FLAG_DESKTOP};
    memcpy(ad.hint, hc, TR_BLE_HINT_LEN);
    CHECK(tr_ble_should_connect(true, key, base, false, &ad));
    CHECK(!tr_ble_should_connect(false, NULL, base, false, &ad));
    CHECK(!tr_ble_should_connect(false, NULL, base, true, &ad));

    /* Stranger flag connects only while looking. */
    memcpy(ad.hint, hm2, TR_BLE_HINT_LEN);
    ad.flags = TR_BLE_FLAG_DESKTOP | TR_BLE_FLAG_STRANGERS;
    CHECK(!tr_ble_should_connect(true, key, base, false, &ad));
    CHECK(tr_ble_should_connect(true, key, base, true, &ad));
    CHECK(!tr_ble_should_connect(false, NULL, base, false, &ad));
    CHECK(tr_ble_should_connect(false, NULL, base, true, &ad));
}

typedef struct {
    tr_ble_t *owner;
    tr_ble_state_t init_state;
    int power_calls;
    bool last_power;
    int ad_calls;
    bool last_ad_on;
    uint8_t last_ad[TR_BLE_AD_LEN];
    int scan_calls;
    bool last_scan;
    int state_events;
    tr_ble_state_t last_state;
    int peer_events;
    tr_ble_peer_t last_peer;
} mock_ble_t;

static tr_ble_state_t mock_open(void *ctx, tr_ble_t *owner) {
    mock_ble_t *m = ctx;
    m->owner = owner;
    return m->init_state;
}

static void mock_close(void *ctx) { (void)ctx; }

static bool mock_set_powered(void *ctx, bool on) {
    mock_ble_t *m = ctx;
    m->power_calls++;
    m->last_power = on;
    tr_ble_report_state(m->owner, on ? TR_BLE_READY : TR_BLE_OFF);
    return true;
}

static bool mock_update_ad(void *ctx, bool advertise, const uint8_t data[TR_BLE_AD_LEN]) {
    mock_ble_t *m = ctx;
    m->ad_calls++;
    m->last_ad_on = advertise;
    if (advertise && data) memcpy(m->last_ad, data, TR_BLE_AD_LEN);
    return true;
}

static bool mock_set_scanning(void *ctx, bool on) {
    mock_ble_t *m = ctx;
    m->scan_calls++;
    m->last_scan = on;
    return true;
}

static void on_state(void *user, tr_ble_state_t st) {
    mock_ble_t *m = user;
    m->state_events++;
    m->last_state = st;
}

static void on_peer(void *user, const tr_ble_peer_t *peer) {
    mock_ble_t *m = user;
    m->peer_events++;
    m->last_peer = *peer;
}

static void test_state_machine(void) {
    /* Missing backend reports UNAVAILABLE. */
    uint8_t hint[TR_BLE_HINT_LEN] = {1, 2, 3, 4, 5, 6};
    tr_ble_t *none = tr_ble_start_with_backend(NULL, NULL, NULL);
    CHECK(none != NULL);
    CHECK(tr_ble_state(none) == TR_BLE_UNAVAILABLE);
    CHECK(!tr_ble_set_powered(none, true));
    CHECK(!tr_ble_update(none, true, 0x0081, TR_BLE_FLAG_DESKTOP, hint));
    CHECK(!tr_ble_set_scanning(none, true));
    tr_ble_stop(none);

    /* Adapter starts OFF and MUST remain OFF until explicitly powered on. */
    mock_ble_t m = {.init_state = TR_BLE_OFF};
    tr_ble_backend_t be = {
        .ctx = &m,
        .open = mock_open,
        .close = mock_close,
        .set_powered = mock_set_powered,
        .update_ad = mock_update_ad,
        .set_scanning = mock_set_scanning,
    };
    tr_ble_callbacks_t cbs = {.on_state = on_state, .on_peer = on_peer};
    tr_ble_t *b = tr_ble_start_with_backend(&be, &cbs, &m);
    CHECK(b != NULL);
    CHECK(tr_ble_state(b) == TR_BLE_OFF);
    CHECK(m.power_calls == 0);
    CHECK(m.state_events == 1 && m.last_state == TR_BLE_OFF);
    CHECK(!tr_ble_set_scanning(b, true));

    /* Explicit power-on transitions OFF -> READY. */
    CHECK(tr_ble_set_powered(b, true));
    CHECK(m.power_calls == 1 && m.last_power);
    CHECK(tr_ble_state(b) == TR_BLE_READY);
    CHECK(m.state_events == 2 && m.last_state == TR_BLE_READY);

    /* Duplicate state report does not re-fire callback. */
    tr_ble_report_state(b, TR_BLE_READY);
    CHECK(m.state_events == 2);

    /* Advertisement encode + update. */
    CHECK(tr_ble_update(b, true, 0x0085, TR_BLE_FLAG_DESKTOP | TR_BLE_FLAG_HOST, hint));
    CHECK(m.ad_calls == 1 && m.last_ad_on);
    tr_ble_ad_t decoded = {0};
    CHECK(tr_ble_ad_decode(m.last_ad, TR_BLE_AD_LEN, &decoded));
    CHECK(decoded.psm == 0x0085);
    CHECK(decoded.flags == (TR_BLE_FLAG_DESKTOP | TR_BLE_FLAG_HOST));
    CHECK(memcmp(decoded.hint, hint, TR_BLE_HINT_LEN) == 0);

    CHECK(tr_ble_update(b, false, 0, 0, NULL));
    CHECK(m.ad_calls == 2 && !m.last_ad_on);

    /* Scanning toggle while READY. */
    CHECK(tr_ble_set_scanning(b, true));
    CHECK(m.scan_calls == 1 && m.last_scan);
    CHECK(tr_ble_set_scanning(b, false));
    CHECK(m.scan_calls == 2 && !m.last_scan);

    /* Peer seen / updated / gone. */
    tr_ble_peer_t p = {
        .bdaddr = {0x66, 0x55, 0x44, 0x33, 0x22, 0x11},
        .addr_type = TR_BLE_BDADDR_LE_RANDOM,
        .ad = decoded,
        .present = true,
    };
    tr_ble_report_peer(b, &p);
    CHECK(m.peer_events == 1 && m.last_peer.present && m.last_peer.ad.psm == 0x0085);

    p.ad.psm = 0x0090;
    tr_ble_report_peer(b, &p);
    CHECK(m.peer_events == 2 && m.last_peer.present && m.last_peer.ad.psm == 0x0090);

    p.present = false;
    tr_ble_report_peer(b, &p);
    CHECK(m.peer_events == 3 && !m.last_peer.present);

    /* Adapter turned off externally. */
    tr_ble_report_state(b, TR_BLE_OFF);
    CHECK(tr_ble_state(b) == TR_BLE_OFF);
    CHECK(m.state_events == 3 && m.last_state == TR_BLE_OFF);

    tr_ble_stop(b);
}

static void test_modes(void) {
    CHECK(tr_ble_mode_ok(0, 0, 3));
    CHECK(!tr_ble_mode_ok(0, 0, 1));
    CHECK(!tr_ble_mode_ok(0, 0, 0));
    CHECK(!tr_ble_mode_ok(0, 0, 4));
    CHECK(tr_ble_mode_ok(-1, ENOPROTOOPT, 0xff));
    CHECK(!tr_ble_mode_ok(-1, EBADF, 0xff));

    int fd = socket(31, SOCK_STREAM, 0);
    if (fd < 0) {
        puts("test_modes: skipped");
        return;
    }
    struct {
        sa_family_t l2_family;
        uint16_t l2_psm;
        uint8_t l2_bdaddr[6];
        uint16_t l2_cid;
        uint8_t l2_bdaddr_type;
    } local = {
        .l2_family = 31,
        .l2_bdaddr_type = 1,
    };
    if (bind(fd, (const struct sockaddr *)&local, sizeof(local)) != 0) {
        puts("test_modes: skipped");
        close(fd);
        return;
    }
    uint8_t mode = 0xff;
    socklen_t len = sizeof(mode);
    int rc = getsockopt(fd, 274, 15, &mode, &len);
    int err = errno;
    close(fd);
    CHECK(tr_ble_mode_ok(rc, err, mode));
}

static void test_adv(void) {
    CHECK(tr_ble_adv_wait_ms(0) == 30000);
    CHECK(tr_ble_adv_wait_ms(1) == 120000);
    CHECK(tr_ble_adv_wait_ms(2) == 600000);
    CHECK(tr_ble_adv_wait_ms(3) == 1800000);
    CHECK(tr_ble_adv_wait_ms(4) == 1800000);
#ifdef GHOSTDESK_HAS_SDBUS
    size_t len = tr_ble_adv_encoded_len();
    CHECK(len <= 31);
    CHECK(len == 3 + 2 + 16 + TR_BLE_AD_LEN);
#endif
}

int main(void) {
    test_fixtures();
    test_window_and_policy();
    test_state_machine();
    test_modes();
    test_adv();
    puts("test_ble: OK");
    return 0;
}
