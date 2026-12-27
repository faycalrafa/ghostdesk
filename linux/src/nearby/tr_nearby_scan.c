#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define SCAN_AT_ONCE 50
#define SCAN_WAIT_MS 500

static uint32_t slash24(uint32_t addr) { return addr & htonl(0xFFFFFF00u); }

void tr_nearby_search_count_locked(tr_nearby_t *n, uint32_t addr, tr_nearby_by_t by) {
    uint8_t last = (uint8_t)(ntohl(addr) & 0xFFu);
    for (size_t i = 0; i < TR_NEARBY_SEARCH_NETS; ++i) {
        tr_nearby_searched_t *s = &n->search->nets[i];
        if (s->present && s->net == slash24(addr)) s->heard[by][last / 8] |= (uint8_t)(1u << (last % 8));
    }
}

static unsigned count_bits(const uint8_t bits[32]) {
    unsigned count = 0;
    for (size_t i = 0; i < 32; ++i) count += (unsigned)__builtin_popcount(bits[i]);
    return count;
}

void tr_nearby_search_json(tr_nearby_t *n, tr_jb_t *jb) {
    static const char *const by[TR_NEARBY_BY_COUNT] = {"beacon", "mdns", "search"};
    tr_nearby_searched_t nets[TR_NEARBY_SEARCH_NETS];
    pthread_mutex_lock(&n->mu);
    memcpy(nets, n->search->nets, sizeof(nets));
    pthread_mutex_unlock(&n->mu);
    tr_jb_kv_arr_begin(jb, "search");
    for (size_t i = 0; i < TR_NEARBY_SEARCH_NETS; ++i) {
        if (!nets[i].present) continue;
        char ip[INET_ADDRSTRLEN] = "", net[INET_ADDRSTRLEN + 4];
        struct in_addr in = {.s_addr = nets[i].net};
        (void)inet_ntop(AF_INET, &in, ip, sizeof(ip));
        snprintf(net, sizeof(net), "%s/24", ip);
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "net", net);
        tr_jb_kv_str(jb, "interface", nets[i].interface);
        for (int k = 0; k < TR_NEARBY_BY_COUNT; ++k) tr_jb_kv_uint(jb, by[k], count_bits(nets[i].heard[k]));
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
}

static void opened(tr_nearby_t *n, uint32_t addr, uint16_t port) {
    pthread_mutex_lock(&n->mu);
    tr_nearby_search_count_locked(n, addr, TR_NEARBY_BY_SEARCH);
    pthread_mutex_unlock(&n->mu);
    tr_nearby_mesh_hint(n, addr, port);
}

/* False when the engine stops. */
static bool knock(tr_nearby_t *n, const uint32_t *addrs, size_t count, uint16_t port, size_t *found) {
    struct pollfd p[SCAN_AT_ONCE + 1];
    p[0] = (struct pollfd){.fd = n->stop_fd, .events = POLLIN};
    size_t open = 0;
    for (size_t i = 0; i < count; ++i) {
        int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons(port), .sin_addr = {.s_addr = addrs[i]}};
        int rc = fd < 0 ? -1 : connect(fd, (const struct sockaddr *)&sa, sizeof(sa));
        if (rc == 0) {
            opened(n, addrs[i], port);
            (*found)++;
        } else if (fd >= 0 && errno == EINPROGRESS) {
            p[i + 1] = (struct pollfd){.fd = fd, .events = POLLOUT};
            open++;
            continue;
        }
        if (fd >= 0) close(fd);
        p[i + 1] = (struct pollfd){.fd = -1};
    }
    int64_t deadline = tr_nearby_now_ms() + SCAN_WAIT_MS;
    bool stopped = false;
    while (open > 0 && !stopped) {
        int64_t left = deadline - tr_nearby_now_ms();
        if (left <= 0 || poll(p, count + 1, (int)left) <= 0) break;
        stopped = p[0].revents != 0;
        for (size_t i = 0; i < count && !stopped; ++i) {
            struct pollfd *f = &p[i + 1];
            if (f->fd < 0 || !f->revents) continue;
            int err = 0;
            socklen_t len = sizeof(err);
            if (getsockopt(f->fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0) {
                opened(n, addrs[i], port);
                (*found)++;
            }
            close(f->fd);
            f->fd = -1;
            open--;
        }
    }
    for (size_t i = 0; i < count; ++i) {
        if (p[i + 1].fd >= 0) close(p[i + 1].fd);
    }
    return !stopped;
}

size_t tr_nearby_scan_net(tr_nearby_t *n, uint32_t addr, uint32_t mask, uint16_t port) {
    uint32_t batch[SCAN_AT_ONCE];
    size_t count = 0, found = 0;
    for (uint32_t host = 1; host <= 254; ++host) {
        uint32_t other = slash24(addr) | htonl(host);
        if (other != addr && ((other ^ addr) & mask) == 0) batch[count++] = other;
        if (count == SCAN_AT_ONCE || (host == 254 && count > 0)) {
            if (!knock(n, batch, count, port, &found)) break;
            count = 0;
        }
    }
    return found;
}
