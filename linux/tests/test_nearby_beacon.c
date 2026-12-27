/* The beacon, the search and the network filter. Everything stays on loopback. */

#include "test_nearby_util.h"

#include "nearby/tr_nearby_beacon.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>

#define ID "0123456789abcdef0123456789abcdef"
#define GOOD "{\"v\":1,\"t\":\"here\",\"id\":\"" ID "\",\"port\":7445}"

static bool parses(const char *json) {
    char id[33];
    uint16_t port = 0;
    return tr_nearby_beacon_parse(json, strlen(json), id, &port);
}

static void test_parse(void) {
    char id[33] = "";
    uint16_t port = 0;
    assert(tr_nearby_beacon_parse(GOOD, strlen(GOOD), id, &port) && port == 7445 && strcmp(id, ID) == 0);
    char longer[TR_NEARBY_BEACON_MAX + 2];
    snprintf(longer, sizeof(longer), "%-*s", TR_NEARBY_BEACON_MAX + 1, GOOD);
    assert(!parses(longer));
    longer[TR_NEARBY_BEACON_MAX] = '\0';
    assert(parses(longer));
    assert(!parses("{\"v\":2,\"t\":\"here\",\"id\":\"" ID "\",\"port\":7445}"));
    assert(!parses("{\"v\":1,\"t\":\"gone\",\"id\":\"" ID "\",\"port\":7445}"));
    assert(!parses("{\"v\":1,\"t\":\"here\",\"id\":\"0123\",\"port\":7445}"));
    assert(!parses("{\"v\":1,\"t\":\"here\",\"port\":7445}"));
    assert(!parses("{\"v\":1,\"t\":\"here\",\"id\":\"" ID "\",\"port\":0}"));
    assert(!parses("{\"v\":1,\"t\":\"here\",\"id\":\"" ID "\",\"port\":70000}"));
    assert(!parses("{\"v\":1,"));
}

static void test_other_net(void) {
    uint32_t addr = inet_addr("192.168.1.10"), mask = inet_addr("255.255.255.0");
    assert(tr_nearby_discovery_wants(addr, mask, "192.168.1.200"));
    assert(!tr_nearby_discovery_wants(addr, mask, "192.168.2.200"));
    assert(!tr_nearby_discovery_wants(addr, mask, "10.0.0.1"));
    assert(!tr_nearby_discovery_wants(addr, mask, "nonsense"));
    assert(tr_nearby_discovery_wants(addr, mask, "127.0.0.1"));
}

/* A port that nothing holds now. */
static uint16_t free_port(void) {
    uint16_t port = 0;
    int fd = tr_nearby_open_listener(0, &port);
    assert(fd >= 0);
    close(fd);
    return port;
}

static tr_nearby_t *engine(const char *key, uint16_t port) {
    tr_nearby_config_t cfg = {.identity_path = in_root(key), .display_name = key, .port = port,
                              .transfer = g_transfer, .discovery = true};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n);
    return n;
}

static bool lists(tr_nearby_t *n, tr_nearby_t *other) {
    tr_nearby_device_t list[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(n, list, TR_NEARBY_DEVICES_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (strcmp(list[i].id, tr_nearby_id(other)) == 0) return true;
    }
    return false;
}

static unsigned heard(tr_nearby_t *n, tr_nearby_by_t by) {
    unsigned count = 0;
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < TR_NEARBY_SEARCH_NETS; ++i) {
        for (size_t k = 0; k < 32; ++k) count += (unsigned)__builtin_popcount(n->search->nets[i].heard[by][k]);
    }
    pthread_mutex_unlock(&n->mu);
    return count;
}

/* Both see each other: by the beacon, or with it off by the search, which needs one port. */
static void test_find(bool beacon) {
    uint16_t port = free_port();
    /* Every run uses 127.0.0.1: on one port, runs at once would fill each other's lists. */
    tr_nearby_test_beacon_port(port);
    tr_nearby_test_discovery(true, false, beacon, port);
    tr_nearby_t *a = engine("beacon-a", beacon ? 0 : port), *b = engine("beacon-b", beacon ? 0 : port);
    if (beacon) {
        WAIT(lists(a, b) && lists(b, a));
        /* `b` may hear `a` and introduce itself before its own first beacon is out. */
        WAIT(heard(a, TR_NEARBY_BY_BEACON) >= 1);
    } else { /* `a` holds the port, so `b` has another one and finds `a` */
        assert(tr_nearby_port(a) == port);
        tr_nearby_scan_now(b);
        WAIT(lists(b, a));
        assert(heard(b, TR_NEARBY_BY_SEARCH) >= 1 && heard(b, TR_NEARBY_BY_BEACON) == 0);
    }
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    tr_jb_obj_begin(&jb);
    tr_nearby_search_json(b, &jb);
    tr_jb_obj_end(&jb);
    char *json = tr_jb_take(&jb, NULL);
    assert(json && strstr(json, "\"net\":\"127.0.0.0/24\""));
    free(json);
    tr_nearby_stop(a);
    tr_nearby_stop(b);
}

int main(void) {
    strcpy(g_root, "/tmp/gd-beacon-XXXXXX");
    assert(mkdtemp(g_root));
    snprintf(g_down, sizeof(g_down), "%s/Downloads", g_root);
    assert(mkdir(g_down, 0700) == 0);
    g_transfer = tr_transfer_create();
    assert(g_transfer);
    test_parse();
    test_other_net();
    test_find(true);
    test_find(false);
    tr_transfer_destroy(g_transfer);
    rmdir(g_down);
    unlink(in_root("beacon-a"));
    unlink(in_root("beacon-b"));
    rmdir(g_root);
    puts("test_nearby_beacon: ok");
    return 0;
}
