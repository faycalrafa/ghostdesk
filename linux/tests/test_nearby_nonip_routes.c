#include "test_nearby_util.h"

#include <arpa/inet.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>

#define MIN_MS (60 * 1000)

/* Wrap tr_ble_connect() to verify Bluetooth routes dispatch without TCP connect(). */
static int g_ble_calls;
static tr_nearby_bt_addr_t g_last_bt;

tr_nearby_io_t __wrap_tr_ble_connect(tr_nearby_tls_t *out, const tr_nearby_bt_addr_t *bt, int64_t deadline) {
    (void)deadline;
    g_ble_calls++;
    if (bt) g_last_bt = *bt;
    if (out) {
        out->fd = -1;
        out->ssl = NULL;
        out->broken = false;
    }
    return TR_NEARBY_IO_LOST;
}

static void test_route_priority(void) {
    assert(TR_NEARBY_LAN == 0);
    assert(TR_NEARBY_DIRECT == 1);
    assert(TR_NEARBY_TAILNET == 2);
    assert(TR_NEARBY_REACH == 3 && TR_NEARBY_BLUETOOTH == 4);
    assert(TR_NEARBY_ROUTES == 5);

    assert(strcmp(tr_nearby_route_name(TR_NEARBY_LAN), "lan") == 0);
    assert(strcmp(tr_nearby_route_name(TR_NEARBY_DIRECT), "direct") == 0);
    assert(strcmp(tr_nearby_route_name(TR_NEARBY_TAILNET), "tailnet") == 0);
    assert(strcmp(tr_nearby_route_name(TR_NEARBY_BLUETOOTH), "bluetooth") == 0);

    tr_nearby_route_t empty = {0};
    for (int k = 0; k < TR_NEARBY_ROUTES; ++k) assert(!tr_nearby_route_present(&empty, k));

    tr_nearby_route_t bt_only = {.bt = {.bdaddr = {1, 2, 3, 4, 5, 6}, .addr_type = 1, .psm = 0x0081}};
    assert(tr_nearby_route_present(&bt_only, TR_NEARBY_BLUETOOTH));
    assert(!tr_nearby_route_present(&bt_only, TR_NEARBY_LAN));

    tr_nearby_route_t ip_only = {.ip = "192.168.1.5", .port = 7445};
    assert(tr_nearby_route_present(&ip_only, TR_NEARBY_LAN));
    assert(tr_nearby_route_present(&ip_only, TR_NEARBY_DIRECT));
    assert(tr_nearby_route_present(&ip_only, TR_NEARBY_TAILNET));
    assert(!tr_nearby_route_present(&ip_only, TR_NEARBY_BLUETOOTH));

    /* Highest-priority route populates device flags in LAN -> DIRECT -> TAILNET -> BLUETOOTH order. */
    begin(1000);
    const char *id = "0123456789abcdef0123456789abcdef";
    pthread_mutex_lock(&A->mu);
    tr_nearby_seen_t *d = &A->devices[A->device_count++];
    *d = (tr_nearby_seen_t){.found = {.type = "desktop", .name = "Peer"}};
    snprintf(d->found.id, sizeof(d->found.id), "%s", id);
    d->routes[TR_NEARBY_BLUETOOTH] = bt_only;
    pthread_mutex_unlock(&A->mu);

    tr_nearby_device_t list[4];
    assert(tr_nearby_devices(A, list, 4) == 1);
    assert(list[0].via_bluetooth && !list[0].via_tailnet && !list[0].via_direct);

    pthread_mutex_lock(&A->mu);
    d->routes[TR_NEARBY_TAILNET] = (tr_nearby_route_t){.ip = "100.64.0.9", .port = 7445};
    pthread_mutex_unlock(&A->mu);
    assert(tr_nearby_devices(A, list, 4) == 1);
    assert(list[0].via_tailnet && !list[0].via_bluetooth && !list[0].via_direct);

    pthread_mutex_lock(&A->mu);
    d->routes[TR_NEARBY_DIRECT] = (tr_nearby_route_t){.ip = "192.168.49.2", .port = 7445};
    pthread_mutex_unlock(&A->mu);
    assert(tr_nearby_devices(A, list, 4) == 1);
    assert(list[0].via_direct && !list[0].via_tailnet && !list[0].via_bluetooth);

    pthread_mutex_lock(&A->mu);
    d->routes[TR_NEARBY_LAN] = (tr_nearby_route_t){.ip = "192.168.1.9", .port = 7445};
    pthread_mutex_unlock(&A->mu);
    assert(tr_nearby_devices(A, list, 4) == 1);
    assert(!list[0].via_direct && !list[0].via_tailnet && !list[0].via_bluetooth);

    end(0);
}

static void test_bt_guard_key_and_bucket(void) {
    const uint8_t bd1[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01};
    const uint8_t bd2[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x02};
    uint32_t k1 = tr_nearby_bt_key(bd1);
    uint32_t k2 = tr_nearby_bt_key(bd2);

    assert(tr_nearby_key_is_bluetooth(k1));
    assert(tr_nearby_key_is_bluetooth(k2));
    assert((ntohl(k1) & 0xF0000000u) == 0xF0000000u);
    assert((ntohl(k2) & 0xF0000000u) == 0xF0000000u);
    assert(k1 != k2);

    /* Reserved 240.0.0.0/4 keys are rejected by IP and peer allow-lists. */
    tr_nearby_net_t nets[] = {{.addr = inet_addr("192.168.1.1"), .mask = inet_addr("255.255.255.0")}};
    assert(!tr_nearby_ip_allowed(k1));
    assert(!tr_nearby_peer_allowed(k1, nets, 1));
    /* Legitimate private IPs with high last octet remain allowed. */
    assert(!tr_nearby_key_is_bluetooth(inet_addr("192.168.1.240")));
    assert(tr_nearby_ip_allowed(inet_addr("192.168.1.240")));
    assert(tr_nearby_ip_allowed(inet_addr("10.255.255.255")));
    assert(tr_nearby_peer_allowed(inet_addr("192.168.1.240"), nets, 1));

    /* Global 10-strike BT bucket across rotated BLE addresses. */
    tr_nearby_guard_t g = {0};
    for (int i = 0; i < 9; ++i) {
        uint8_t bd[6] = {0x02, 0x00, 0x00, 0x00, 0x00, (uint8_t)i};
        uint32_t key = tr_nearby_bt_key(bd);
        tr_nearby_guard_strike(&g, key, i * 1000);
        assert(!tr_nearby_guard_bt_blocked(&g, i * 1000));
        assert(!tr_nearby_guard_blocked(&g, key, i * 1000));
    }
    uint8_t tenth[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x09};
    tr_nearby_guard_strike(&g, tr_nearby_bt_key(tenth), 9000);
    assert(tr_nearby_guard_bt_blocked(&g, 9000));
    /* An unseen rotated BLE address is also blocked during the 10-minute window. */
    uint8_t fresh[6] = {0x02, 0x99, 0x88, 0x77, 0x66, 0x55};
    assert(tr_nearby_guard_blocked(&g, tr_nearby_bt_key(fresh), 9000 + 10 * MIN_MS - 1));
    assert(!tr_nearby_guard_bt_blocked(&g, 9000 + 10 * MIN_MS));
    assert(!tr_nearby_guard_blocked(&g, tr_nearby_bt_key(fresh), 9000 + 10 * MIN_MS));
}

static void test_bt_dial_dispatches_without_tcp(void) {
    tr_nearby_route_t r = {
        .ip = "999.999.999.999",
        .port = 7445,
        .bt = {.bdaddr = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66}, .addr_type = 1, .psm = 0x0080},
    };
    tr_nearby_tls_t t = {.fd = -1, .stop_fd = {-1, -1}};
    g_ble_calls = 0;
    assert(tr_nearby_dial(&t, TR_NEARBY_BLUETOOTH, &r, tr_nearby_now_ms() + 1000) == TR_NEARBY_IO_LOST);
    assert(g_ble_calls == 1);
    assert(g_last_bt.psm == 0x0080);
    assert(memcmp(g_last_bt.bdaddr, r.bt.bdaddr, 6) == 0);
    assert(t.fd == -1);
}

typedef struct {
    tr_nearby_t *n;
    tr_nearby_tls_t server;
    char peer_id[33];
    uint32_t addr;
    char json[256];
} access_arg_t;

static void *run_access_asked(void *arg) {
    access_arg_t *a = arg;
    tr_nearby_access_asked(a->n, &a->server, a->peer_id, a->addr, a->json, strlen(a->json), NULL);
    return NULL;
}

typedef struct {
    tr_nearby_tls_t *t;
    SSL_CTX *ctx;
} hs_pair_t;

static void *run_server_handshake(void *arg) {
    hs_pair_t *pr = arg;
    assert(tr_nearby_tls_handshake(pr->t, pr->ctx, true, soon()) == TR_NEARBY_IO_OK);
    return NULL;
}

static void test_bt_screen_access_refused(void) {
    begin(1000);

    /* Outgoing request to a Bluetooth-only desktop is refused with "unavailable". */
    const char *bt_id = "abcdef0123456789abcdef0123456789";
    pthread_mutex_lock(&A->mu);
    tr_nearby_seen_t *d = &A->devices[A->device_count++];
    *d = (tr_nearby_seen_t){.found = {.type = "desktop", .name = "BT-PC"}};
    snprintf(d->found.id, sizeof(d->found.id), "%s", bt_id);
    d->routes[TR_NEARBY_BLUETOOTH] = (tr_nearby_route_t){.bt = {.bdaddr = {1, 2, 3, 4, 5, 6}, .psm = 0x0081}};
    pthread_mutex_unlock(&A->mu);

    char access_id[17] = "", err[300] = "";
    assert(!tr_nearby_connect(A, bt_id, access_id, err, sizeof(err)));
    assert(strcmp(err, "unavailable") == 0);

    /* Incoming screen-access request with a Bluetooth guard key is refused with "unavailable". */
    int sv[2];
    assert(socketpair(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0, sv) == 0);
    raw_t client;
    raw_identity(&client, "bt-client");
    client.t = (tr_nearby_tls_t){.fd = sv[0], .stop_fd = {-1, -1}};
    uint8_t bd[6] = {0xAA, 0x11, 0x22, 0x33, 0x44, 0x55};
    access_arg_t a = {
        .n = B,
        .server = {.fd = sv[1], .stop_fd = {B->stop_fd, -1}},
        .addr = tr_nearby_bt_key(bd),
        .json = "{\"type\":\"connect\",\"v\":1,\"name\":\"Phone\",\"device\":\"phone\"}",
    };
    snprintf(a.peer_id, sizeof(a.peer_id), "%s", client.identity.id);

    pthread_t th;
    hs_pair_t pr = {.t = &a.server, .ctx = B->ctx};
    assert(pthread_create(&th, NULL, run_server_handshake, &pr) == 0);
    assert(tr_nearby_tls_handshake(&client.t, client.ctx, false, soon()) == TR_NEARBY_IO_OK);
    pthread_join(th, NULL);

    assert(pthread_create(&th, NULL, run_access_asked, &a) == 0);
    raw_expect(&client, "refuse", "unavailable");
    pthread_join(th, NULL);
    raw_close(&client);

    end(0);
}

int main(void) {
    signal(SIGPIPE, SIG_IGN);
    snprintf(g_root, sizeof(g_root), "/tmp/tr-nearby-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/down", g_root);
    assert(mkdir(g_down, 0700) == 0 && setenv("XDG_DOWNLOAD_DIR", g_down, 1) == 0);
    assert((g_transfer = tr_transfer_create()));
    int fds = count_fds();
    test_route_priority();
    test_bt_guard_key_and_bucket();
    test_bt_dial_dispatches_without_tcp();
    test_bt_screen_access_refused();
    assert(count_fds() == fds);
    tr_transfer_destroy(g_transfer);
    char cmd[128];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s'", g_root);
    assert(system(cmd) == 0);
    puts("test_nearby_routes: OK");
    return 0;
}
