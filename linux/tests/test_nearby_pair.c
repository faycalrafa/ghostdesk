#include "test_nearby_pair.h"

#include <arpa/inet.h>
#include <string.h>
#include <sys/socket.h>

fake_t g_a = {.mu = PTHREAD_MUTEX_INITIALIZER}, g_b = {.mu = PTHREAD_MUTEX_INITIALIZER};
uint16_t g_port;

static bool fake_tailnet(void *user, tr_nearby_tailnet_t *out, const atomic_bool *stop) {
    (void)stop;
    fake_t *f = user;
    f->reads++;
    pthread_mutex_lock(&f->mu);
    *out = f->net;
    pthread_mutex_unlock(&f->mu);
    return out->own != 0;
}

void set_own(fake_t *f, const char *ip) {
    pthread_mutex_lock(&f->mu);
    f->net.own = ip ? inet_addr(ip) : 0;
    pthread_mutex_unlock(&f->mu);
}

void add_peer(fake_t *f, const char *ip, bool is_phone) {
    f->net.peers[f->net.count].addr = inet_addr(ip);
    f->net.peers[f->net.count++].is_phone = is_phone;
}

tr_nearby_t *begin_one(const char *key, fake_t *f, const char *own, uint16_t port) {
    f->net = (tr_nearby_tailnet_t){.own = inet_addr(own)};
    f->reads = 0;
    tr_nearby_config_t cfg = {.identity_path = in_root(key), .display_name = key, .transfer = g_transfer,
                              .port = port, .tailnet = fake_tailnet, .user = f};
    tr_nearby_t *n = tr_nearby_start(&cfg);
    assert(n && (port == 0 || tr_nearby_port(n) == port));
    (void)tr_nearby_set_own_tailnet(n, inet_addr(own)); /* before any search */
    return n;
}

void search(tr_nearby_t *n) { assert(tr_nearby_spawn(n, tr_nearby_tailnet_main, n)); }

void begin_pair(void) {
    A = begin_one("a", &g_a, A_IP, 0);
    B = begin_one("b", &g_b, B_IP, g_port);
    add_peer(&g_a, B_IP, false);
}

size_t listed(tr_nearby_t *n, tr_nearby_device_t *first) {
    tr_nearby_device_t list[TR_NEARBY_DEVICES_MAX];
    size_t count = tr_nearby_devices(n, list, TR_NEARBY_DEVICES_MAX);
    if (first && count) *first = list[0];
    return count;
}

bool only(tr_nearby_t *n, const tr_nearby_t *who, bool via_tailnet) {
    tr_nearby_device_t d;
    return listed(n, &d) == 1 && strcmp(d.id, tr_nearby_id(who)) == 0 &&
           strcmp(d.name, tr_nearby_name(who)) == 0 && d.via_tailnet == via_tailnet;
}

int silent_at(const char *ip, uint16_t port) {
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons(port), .sin_addr.s_addr = inet_addr(ip)};
    int one = 1, fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    assert(fd >= 0 && setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one)) == 0 &&
           bind(fd, (const struct sockaddr *)&sa, sizeof(sa)) == 0 && listen(fd, 16) == 0);
    return fd;
}

uint16_t port_of(int fd) {
    struct sockaddr_in sa;
    socklen_t len = sizeof(sa);
    assert(getsockname(fd, (struct sockaddr *)&sa, &len) == 0);
    return ntohs(sa.sin_port);
}

/* A free one; the usual one may be in real use. */
void pick_port(void) {
    int probe = tr_nearby_open_listener(0, &g_port);
    assert(probe >= 0);
    close(probe);
    tr_nearby_test_ask_port(g_port);
}
