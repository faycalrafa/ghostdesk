#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <time.h>
#include <unistd.h>

#define BLE_LOOK_MS 30000
#define BLE_BRIEF_MS 20000
#define BLE_TICK_MS 5000
#define BLE_DEDUP_MS 30000
#define BLE_CONNECT_MS 8000
#define BLE_SEEN_MAX 32

typedef struct {
    bool used;
    tr_nearby_bt_addr_t bt;
    int64_t tried_ms;
} ble_seen_t;

typedef struct tr_ble_bridge {
    tr_nearby_t *owner;
    tr_ble_t *ble;
    int wake_fd;
    int l2cap_fd;
    uint16_t psm;
    uint64_t rand_hour;
    uint8_t rand_hint[TR_BLE_HINT_LEN];
    bool has_rand_hint;
    bool ad_active;
    uint8_t last_ad_flags;
    uint16_t last_ad_psm;
    uint8_t last_ad_hint[TR_BLE_HINT_LEN];
    bool scan_active;
    pthread_mutex_t mu;
    ble_seen_t seen[BLE_SEEN_MAX];
} tr_ble_bridge_t;

typedef struct {
    tr_nearby_t *owner;
    tr_nearby_bt_addr_t bt;
} ble_dial_arg_t;

static void ring_fd(int fd) {
    if (fd < 0) return;
    uint64_t one = 1;
    ssize_t ignored = write(fd, &one, sizeof(one));
    (void)ignored;
}

static bool load_hint_key(tr_nearby_t *n, uint8_t out_key[TR_BLE_KEY_LEN]) {
    if (!n->trust) return false;
    tr_nearby_account_t acct;
    if (!tr_nearby_trust_account(n->trust, &acct)) return false;
    size_t len = strlen(acct.secret);
    bool ok = len > 0 && tr_ble_hint_key((const uint8_t *)acct.secret, len, out_key);
    OPENSSL_cleanse(&acct, sizeof(acct));
    return ok;
}

static bool is_scanning_window(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    int64_t now = tr_nearby_tailnet_ms(n);
    bool looking = n->looked_ms != 0 && now - n->looked_ms < BLE_LOOK_MS;
    bool brief = n->ble_scan_until_ms != 0 && now < n->ble_scan_until_ms;
    pthread_mutex_unlock(&n->mu);
    return looking || brief;
}

static bool dedup_allow(tr_ble_bridge_t *br, const tr_nearby_bt_addr_t *bt, int64_t now) {
    pthread_mutex_lock(&br->mu);
    ble_seen_t *slot = NULL;
    for (size_t i = 0; i < BLE_SEEN_MAX; ++i) {
        ble_seen_t *s = &br->seen[i];
        if (s->used && s->bt.psm == bt->psm && memcmp(s->bt.bdaddr, bt->bdaddr, 6) == 0) {
            if (now - s->tried_ms < BLE_DEDUP_MS) {
                pthread_mutex_unlock(&br->mu);
                return false;
            }
            s->tried_ms = now;
            pthread_mutex_unlock(&br->mu);
            return true;
        }
        if (!slot || !s->used || s->tried_ms < slot->tried_ms) slot = s;
    }
    if (slot) *slot = (ble_seen_t){.used = true, .bt = *bt, .tried_ms = now};
    pthread_mutex_unlock(&br->mu);
    return true;
}

static void *ble_hello_main(void *arg) {
    ble_dial_arg_t *a = arg;
    tr_nearby_t *n = a->owner;
    tr_nearby_bt_addr_t bt = a->bt;
    free(a);

    tr_nearby_tls_t t = {.fd = -1, .stop_fd = {n->stop_fd, -1}};
    int64_t deadline = tr_nearby_now_ms() + BLE_CONNECT_MS;
    if (tr_ble_connect(&t, &bt, deadline) == TR_NEARBY_IO_OK &&
        tr_nearby_tls_handshake(&t, n->ctx, false, deadline) == TR_NEARBY_IO_OK) {
        char peer_id[TR_NEARBY_ID_LEN + 1];
        if (tr_nearby_tls_peer_id(&t, peer_id)) {
            tr_nearby_hello_t own = {.device = "desktop"};
            memcpy(own.name, n->name, sizeof(own.name));
            tr_nearby_own_user(n, own.user);
            if (tr_nearby_frame_write(&t, tr_nearby_hello_build(&own, false),
                                      TR_NEARBY_HANDSHAKE_MS) == TR_NEARBY_IO_OK) {
                char *json = NULL;
                size_t len = 0;
                tr_nearby_hello_t reply = {0};
                if (tr_nearby_frame_read(&t, &json, &len, tr_nearby_now_ms() + TR_NEARBY_HANDSHAKE_MS) ==
                        TR_NEARBY_IO_OK &&
                    tr_nearby_hello_parse(json, len, true, &reply)) {
                    tr_nearby_ble_heard(n, peer_id, &reply, &bt);
                }
                free(json);
            }
        }
    }
    tr_nearby_tls_close(&t, false);
    tr_nearby_worker_done(n);
    return NULL;
}

static void on_ble_state(void *user, tr_ble_state_t state) {
    (void)state;
    tr_ble_bridge_t *br = user;
    ring_fd(br->wake_fd);
}

static void on_ble_peer(void *user, const tr_ble_peer_t *peer) {
    tr_ble_bridge_t *br = user;
    if (!peer || !peer->present || peer->ad.psm == 0) return;
    tr_nearby_t *n = br->owner;
    if (n->trust && !tr_nearby_trust_bluetooth(n->trust)) return;

    uint8_t key[TR_BLE_KEY_LEN] = {0};
    bool has_key = load_hint_key(n, key);
    uint64_t now_sec = (uint64_t)time(NULL);
    bool looking = is_scanning_window(n);
    bool go = tr_ble_should_connect(has_key, key, now_sec, looking, &peer->ad);
    OPENSSL_cleanse(key, sizeof(key));
    if (!go) return;

    tr_nearby_bt_addr_t bt = {.addr_type = peer->addr_type, .psm = peer->ad.psm};
    memcpy(bt.bdaddr, peer->bdaddr, 6);
    if (!dedup_allow(br, &bt, tr_nearby_now_ms())) return;

    ble_dial_arg_t *arg = malloc(sizeof(*arg));
    if (!arg) return;
    *arg = (ble_dial_arg_t){.owner = n, .bt = bt};
    if (!tr_nearby_spawn(n, ble_hello_main, arg)) free(arg);
}

static void sync_bridge(tr_ble_bridge_t *br) {
    tr_nearby_t *n = br->owner;
    tr_ble_state_t st = tr_ble_state(br->ble);
    tr_nearby_who_t who = n->trust ? tr_nearby_trust_who(n->trust) : TR_NEARBY_WHO_EVERYONE;
    bool allowed = !n->trust || tr_nearby_trust_bluetooth(n->trust);
    bool want_listen = allowed && st == TR_BLE_READY && tr_nearby_visible(n) && who != TR_NEARBY_WHO_NOBODY;

    if (want_listen && br->l2cap_fd < 0) {
        uint16_t psm = 0;
        int fd = tr_ble_l2cap_listen(&psm);
        if (fd >= 0) {
            br->l2cap_fd = fd;
            br->psm = psm;
        }
    } else if (!want_listen && br->l2cap_fd >= 0) {
        close(br->l2cap_fd);
        br->l2cap_fd = -1;
        br->psm = 0;
    }

    bool want_ad = want_listen && br->psm != 0;
    if (want_ad) {
        uint64_t now_sec = (uint64_t)time(NULL);
        uint64_t hour = now_sec / 3600u;
        uint8_t key[TR_BLE_KEY_LEN] = {0}, hint[TR_BLE_HINT_LEN] = {0};
        if (load_hint_key(n, key)) {
            (void)tr_ble_hint_at(key, now_sec, hint);
            OPENSSL_cleanse(key, sizeof(key));
        } else {
            if (!br->has_rand_hint || br->rand_hour != hour) {
                if (RAND_bytes(br->rand_hint, sizeof(br->rand_hint)) == 1) {
                    br->rand_hour = hour;
                    br->has_rand_hint = true;
                }
            }
            memcpy(hint, br->rand_hint, sizeof(hint));
        }
        uint8_t flags = TR_BLE_FLAG_DESKTOP | (who == TR_NEARBY_WHO_EVERYONE ? TR_BLE_FLAG_STRANGERS : 0);
        if (!br->ad_active || br->last_ad_flags != flags || br->last_ad_psm != br->psm ||
            memcmp(br->last_ad_hint, hint, TR_BLE_HINT_LEN) != 0) {
            (void)tr_ble_update(br->ble, true, br->psm, flags, hint);
            br->ad_active = true;
            br->last_ad_flags = flags;
            br->last_ad_psm = br->psm;
            memcpy(br->last_ad_hint, hint, TR_BLE_HINT_LEN);
        }
    } else if (br->ad_active) {
        (void)tr_ble_update(br->ble, false, 0, 0, NULL);
        br->ad_active = false;
    }

    bool want_scan = allowed && st == TR_BLE_READY && is_scanning_window(n);
    if (want_scan != br->scan_active) {
        (void)tr_ble_set_scanning(br->ble, want_scan);
        br->scan_active = want_scan;
    }
}

static void *ble_bridge_main(void *arg) {
    tr_ble_bridge_t *br = arg;
    tr_nearby_t *n = br->owner;
    tr_ble_callbacks_t cbs = {.on_state = on_ble_state, .on_peer = on_ble_peer};
    tr_ble_t *ble = tr_ble_start(&cbs, br);
    pthread_mutex_lock(&n->mu);
    br->ble = ble;
    pthread_mutex_unlock(&n->mu);

    for (;;) {
        sync_bridge(br);
        struct pollfd p[3] = {
            {.fd = n->stop_fd, .events = POLLIN},
            {.fd = br->wake_fd, .events = POLLIN},
            {.fd = br->l2cap_fd, .events = POLLIN},
        };
        (void)poll(p, 3, BLE_TICK_MS);
        if (p[0].revents) break;
        if (p[1].revents) {
            uint64_t drained = 0;
            ssize_t ignored = read(br->wake_fd, &drained, sizeof(drained));
            (void)ignored;
        }
        if (p[2].revents && br->l2cap_fd >= 0) {
            tr_nearby_bt_addr_t peer = {0};
            int fd = tr_ble_l2cap_accept(br->l2cap_fd, &peer);
            if (fd >= 0) {
                uint32_t key = tr_nearby_bt_key(peer.bdaddr);
                if (!tr_nearby_accept_conn(n, fd, key)) close(fd);
            }
        }
    }

    if (br->ble) {
        tr_ble_t *old = br->ble;
        pthread_mutex_lock(&n->mu);
        br->ble = NULL;
        pthread_mutex_unlock(&n->mu);
        tr_ble_stop(old);
    }
    if (br->l2cap_fd >= 0) {
        close(br->l2cap_fd);
        br->l2cap_fd = -1;
    }
    tr_nearby_worker_done(n);
    return NULL;
}

bool tr_nearby_ble_start(tr_nearby_t *n) {
    tr_ble_bridge_t *br = calloc(1, sizeof(*br));
    if (!br) return false;
    br->owner = n;
    br->l2cap_fd = -1;
    br->wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    pthread_mutex_init(&br->mu, NULL);
    if (br->wake_fd < 0) {
        pthread_mutex_destroy(&br->mu);
        free(br);
        return false;
    }
    n->ble = br;
    if (!tr_nearby_spawn(n, ble_bridge_main, br)) {
        close(br->wake_fd);
        pthread_mutex_destroy(&br->mu);
        free(br);
        n->ble = NULL;
        return false;
    }
    return true;
}

void tr_nearby_ble_destroy(tr_nearby_t *n) {
    tr_ble_bridge_t *br = n->ble;
    if (!br) return;
    n->ble = NULL;
    if (br->wake_fd >= 0) close(br->wake_fd);
    pthread_mutex_destroy(&br->mu);
    free(br);
}

void tr_nearby_ble_wake(tr_nearby_t *n) {
    if (!n) return;
    pthread_mutex_lock(&n->mu);
    int fd = n->ble ? n->ble->wake_fd : -1;
    pthread_mutex_unlock(&n->mu);
    ring_fd(fd);
}

tr_ble_state_t tr_nearby_ble_state(tr_nearby_t *n) {
    if (!n) return TR_BLE_UNAVAILABLE;
    pthread_mutex_lock(&n->mu);
    tr_ble_t *ble = n->ble ? n->ble->ble : NULL;
    tr_ble_state_t st = ble ? tr_ble_state(ble) : TR_BLE_UNAVAILABLE;
    pthread_mutex_unlock(&n->mu);
    return st;
}

bool tr_nearby_ble_set_powered(tr_nearby_t *n, bool on) {
    if (!n) return false;
    pthread_mutex_lock(&n->mu);
    tr_ble_t *ble = n->ble ? n->ble->ble : NULL;
    bool ok = ble ? tr_ble_set_powered(ble, on) : false;
    pthread_mutex_unlock(&n->mu);
    if (ok) tr_nearby_ble_wake(n);
    return ok;
}

void tr_nearby_ble_scan_brief(tr_nearby_t *n) {
    if (!n) return;
    pthread_mutex_lock(&n->mu);
    n->ble_scan_until_ms = tr_nearby_tailnet_ms(n) + BLE_BRIEF_MS;
    int fd = n->ble ? n->ble->wake_fd : -1;
    pthread_mutex_unlock(&n->mu);
    ring_fd(fd);
}
