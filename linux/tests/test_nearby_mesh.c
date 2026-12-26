#define TR_NEARBY_INTERNAL
#include "test_nearby_util.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

/* Verifies mesh hello gossip fill, validation, deduplication, capping, and hint selection. */
static void test_fill_and_ingest(void) {
    tr_nearby_config_t cfg = {.identity_path = in_root("mesh-a"), .display_name = "mesh-a", .transfer = g_transfer};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);

    pthread_mutex_lock(&n->mu);
    n->own_tailnet_ip = inet_addr("100.101.1.10");
    n->device_count = 2;
    memset(&n->devices[0], 0, sizeof(n->devices[0]));
    strcpy(n->devices[0].found.id, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");
    strcpy(n->devices[0].found.name, "peer-a");
    strcpy(n->devices[0].found.type, "phone");
    strcpy(n->devices[0].routes[TR_NEARBY_TAILNET].ip, "100.101.1.20");
    n->devices[0].routes[TR_NEARBY_TAILNET].port = 7445;

    memset(&n->devices[1], 0, sizeof(n->devices[1]));
    strcpy(n->devices[1].found.id, "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
    strcpy(n->devices[1].found.name, "peer-b");
    strcpy(n->devices[1].found.type, "phone");
    strcpy(n->devices[1].routes[TR_NEARBY_LAN].ip, "192.168.1.44");
    n->devices[1].routes[TR_NEARBY_LAN].port = 7445;
    strcpy(n->devices[1].routes[TR_NEARBY_TAILNET].ip, "100.101.1.30");
    n->devices[1].routes[TR_NEARBY_TAILNET].port = 7445;
    pthread_mutex_unlock(&n->mu);

    /* Recipient peer-a must be excluded from gossip; peer-b must carry both LAN and Tailscale IPs. */
    tr_nearby_hello_t out = {0};
    tr_nearby_mesh_fill_hello(n, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", &out);
    bool saw_own_tailnet = false;
    for (size_t i = 0; i < out.ip_count; ++i) {
        if (strcmp(out.ips[i], "100.101.1.10") == 0) saw_own_tailnet = true;
    }
    assert(saw_own_tailnet);
    assert(out.peer_count == 1 && out.peers[0].port == 7445 && out.peers[0].ip_count == 2);
    assert(strcmp(out.peers[0].ips[0], "192.168.1.44") == 0);
    assert(strcmp(out.peers[0].ips[1], "100.101.1.30") == 0);

    /* Ingest filters own/loopback/public IPs, deduplicates, and caps at TR_NEARBY_MESH_HINTS_MAX. */
    tr_nearby_hello_t in = {.ip_count = 4};
    strcpy(in.ips[0], "100.101.1.10"); /* own tailnet -> skipped */
    strcpy(in.ips[1], "127.0.0.1");    /* loopback -> skipped */
    strcpy(in.ips[2], "8.8.8.8");      /* public -> skipped */
    strcpy(in.ips[3], "100.101.1.99"); /* accepted */
    tr_nearby_mesh_ingest(n, inet_addr("100.101.1.99"), 7445, &in);
    tr_nearby_mesh_ingest(n, inet_addr("100.101.1.99"), 7445, &in); /* dup */

    pthread_mutex_lock(&n->mu);
    assert(n->mesh_hint_count == 1);
    uint32_t addr = 0;
    uint16_t port = 0;
    int64_t due = 0;
    assert(tr_nearby_mesh_next_tailnet_locked(n, tr_nearby_tailnet_ms(n), 10000, &addr, &port, &due));
    assert(addr == inet_addr("100.101.1.99") && port == 7445);
    /* Already misses twice -> skipped */
    int64_t now = tr_nearby_tailnet_ms(n);
    tr_nearby_mesh_miss_locked(n, addr, port, now);
    tr_nearby_mesh_miss_locked(n, addr, port, now);
    assert(!tr_nearby_mesh_next_tailnet_locked(n, now, 10000, &addr, &port, &due));
    pthread_mutex_unlock(&n->mu);

    /* Flood beyond cap to verify bounded table. */
    for (int i = 1; i <= 80; ++i) {
        tr_nearby_hello_t flood = {.peer_count = 1};
        flood.peers[0].port = 7445;
        flood.peers[0].ip_count = 1;
        snprintf(flood.peers[0].ips[0], 16, "100.102.0.%d", i);
        tr_nearby_mesh_ingest(n, 0, 0, &flood);
    }
    pthread_mutex_lock(&n->mu);
    assert(n->mesh_hint_count == TR_NEARBY_MESH_HINTS_MAX);
    pthread_mutex_unlock(&n->mu);

    tr_nearby_stop(n);
}

#include <sys/stat.h>

int main(void) {
    strcpy(g_root, "/tmp/gd-mesh-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/Downloads", g_root);
    assert(mkdir(g_down, 0700) == 0);
    g_transfer = tr_transfer_create();
    assert(g_transfer);
    test_fill_and_ingest();
    tr_transfer_destroy(g_transfer);
    rmdir(g_down);
    unlink(in_root("mesh-a"));
    rmdir(g_root);
    puts("test_nearby_mesh: ok");
    return 0;
}
