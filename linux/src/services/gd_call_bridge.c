#define TR_NEARBY_INTERNAL
#include "gd_call_internal.h"

#include "nearby/tr_nearby.h"
#include "nearby/tr_reach.h"

#include <arpa/inet.h>
#include <errno.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

/* The page's WebRTC sends to a UDP socket here, as if it were the other side; what it sends goes
 * through a stream of `reach` (R3, kind 0x81), and what comes from there goes back to it. */

#define AGAIN_MS 1000 /* between two tries for a stream */
#define OPEN_MS 3000

struct gd_call_bridge {
    atomic_int refs; /* the call and the thread */
    atomic_bool quit;
    tr_nearby_t *n;
    char peer[TR_NEARBY_ID_LEN + 1];
    int fd, wake_fd;
    pthread_mutex_t mu; /* guards `last` */
    struct sockaddr_in last;
};

static void unref(gd_call_bridge_t *b) {
    if (atomic_fetch_sub(&b->refs, 1) != 1) return;
    close(b->fd);
    close(b->wake_fd);
    pthread_mutex_destroy(&b->mu);
    free(b);
}

/* The first address of this computer on a network, else 127.0.0.1. With `is`: whether that is one
 * of its addresses. */
static bool own_address(struct in_addr *out, const struct in_addr *is) {
    struct ifaddrs *list = NULL;
    bool found = false;
    if (getifaddrs(&list) != 0) list = NULL;
    for (struct ifaddrs *a = list; a && !found; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || !(a->ifa_flags & IFF_UP)) continue;
        const struct in_addr at = ((const struct sockaddr_in *)(const void *)a->ifa_addr)->sin_addr;
        if (is) found = at.s_addr == is->s_addr;
        else if (!(a->ifa_flags & IFF_LOOPBACK)) *out = at, found = true;
    }
    freeifaddrs(list);
    if (!is && !found) out->s_addr = htonl(INADDR_LOOPBACK);
    return found;
}

static void take(gd_call_bridge_t *b, int64_t *tried) {
    uint8_t data[2048];
    struct sockaddr_in from;
    socklen_t size = sizeof(from);
    ssize_t got = recvfrom(b->fd, data, sizeof(data), MSG_DONTWAIT, (struct sockaddr *)&from, &size);
    /* Only this computer's own programs, and no datagram larger than R3 carries. */
    if (got <= 0 || got > 1400 || !own_address(NULL, &from.sin_addr)) return;
    pthread_mutex_lock(&b->mu);
    b->last = from;
    pthread_mutex_unlock(&b->mu);
    if (tr_reach_dgram_send(b->n, b->peer, data, (size_t)got)) return;
    int64_t now = tr_nearby_now_ms();
    if (now - *tried < AGAIN_MS) return;
    *tried = now;
    if (tr_reach_dgram_open(b->n, b->peer, now + OPEN_MS)) {
        (void)tr_reach_dgram_send(b->n, b->peer, data, (size_t)got);
    }
}

static void *run(void *arg) {
    gd_call_bridge_t *b = arg;
    tr_nearby_t *n = b->n;
    int64_t tried = 0;
    while (!atomic_load(&b->quit)) {
        struct pollfd p[2] = {{.fd = b->fd, .events = POLLIN}, {.fd = b->wake_fd, .events = POLLIN}};
        if (poll(p, 2, -1) < 0 && errno != EINTR) break;
        if (p[0].revents && !atomic_load(&b->quit)) take(b, &tried);
    }
    tr_reach_dgram_close(n, b->peer);
    unref(b);
    tr_nearby_worker_done(n);
    return NULL;
}

gd_call_bridge_t *gd_call_bridge_start(tr_nearby_t *n, const char *peer, char candidate[128]) {
    gd_call_bridge_t *b = calloc(1, sizeof(*b));
    if (!b) return NULL;
    atomic_init(&b->refs, 2);
    b->n = n;
    snprintf(b->peer, sizeof(b->peer), "%s", peer);
    pthread_mutex_init(&b->mu, NULL);
    b->wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    b->fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    struct sockaddr_in at = {.sin_family = AF_INET};
    socklen_t size = sizeof(at);
    (void)own_address(&at.sin_addr, NULL);
    char ip[INET_ADDRSTRLEN] = "";
    if (b->fd < 0 || b->wake_fd < 0 || bind(b->fd, (struct sockaddr *)&at, sizeof(at)) != 0 ||
        getsockname(b->fd, (struct sockaddr *)&at, &size) != 0 ||
        !inet_ntop(AF_INET, &at.sin_addr, ip, sizeof(ip)) || !tr_nearby_spawn(n, run, b)) {
        atomic_store(&b->refs, 1);
        unref(b);
        return NULL;
    }
    snprintf(candidate, 128, "candidate:lo 1 udp 1 %s %u typ host", ip, (unsigned)ntohs(at.sin_port));
    return b;
}

void gd_call_bridge_give(gd_call_bridge_t *b, const uint8_t *data, size_t len) {
    pthread_mutex_lock(&b->mu);
    struct sockaddr_in to = b->last;
    pthread_mutex_unlock(&b->mu);
    if (to.sin_port) (void)sendto(b->fd, data, len, MSG_DONTWAIT, (const struct sockaddr *)&to, sizeof(to));
}

void gd_call_bridge_stop(gd_call_bridge_t *b) {
    atomic_store(&b->quit, true);
    (void)eventfd_write(b->wake_fd, 1);
    unref(b);
}
