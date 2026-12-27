#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

/* After a day without a pause, the next one is short again. */
#define PAUSE_MEMORY_MS (24 * 60 * 60 * 1000)

static uint32_t fnv1a32(const uint8_t *data, size_t len) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; ++i) {
        h ^= (uint32_t)data[i];
        h *= 16777619u;
    }
    return h;
}

uint32_t tr_nearby_bt_key(const uint8_t bdaddr[6]) {
    uint32_t host = 0xF0000000u | (fnv1a32(bdaddr, 6) & 0x0FFFFFFFu);
    return htonl(host);
}

bool tr_nearby_key_is_bluetooth(uint32_t key) {
    return (ntohl(key) & 0xF0000000u) == 0xF0000000u;
}

uint32_t tr_nearby_reach_key(const char *id) {
    uint32_t host = fnv1a32((const uint8_t *)id, strlen(id)) & 0x00FFFFFFu;
    return htonl(host ? host : 1);
}

bool tr_nearby_key_is_reach(uint32_t key) { return key != 0 && (ntohl(key) & 0xFF000000u) == 0; }

bool tr_nearby_ip_allowed(uint32_t addr) {
    if (tr_nearby_key_is_bluetooth(addr)) return false;
    static const struct {
        uint32_t net;
        uint32_t mask;
    } ranges[] = {
        {0x0A000000u, 0xFF000000u}, /* 10/8 */
        {0xAC100000u, 0xFFF00000u}, /* 172.16/12 */
        {0xC0A80000u, 0xFFFF0000u}, /* 192.168/16 */
        {0xA9FE0000u, 0xFFFF0000u}, /* 169.254/16 */
        {0x7F000000u, 0xFF000000u}, /* 127/8 */
    };
    uint32_t ip = ntohl(addr);
    for (size_t i = 0; i < sizeof(ranges) / sizeof(ranges[0]); ++i) {
        if ((ip & ranges[i].mask) == ranges[i].net) return true;
    }
    return false;
}

/* The slot of `addr`, or the least useful one, emptied: free, then the longest
 * idle one that is not blocked, then the one whose block ends first. */
static tr_nearby_guard_slot_t *slot_for(tr_nearby_guard_t *g, uint32_t addr, int64_t now_ms) {
    tr_nearby_guard_slot_t *best = NULL;
    for (size_t i = 0; i < TR_NEARBY_GUARD_SLOTS; ++i) {
        tr_nearby_guard_slot_t *s = &g->slots[i];
        if (s->used && s->addr == addr) return s;
        if (!best) {
            best = s;
        } else if (best->used) {
            bool s_blocked = s->blocked_until > now_ms;
            bool best_blocked = best->blocked_until > now_ms;
            bool better = !s->used || (best_blocked && !s_blocked) ||
                          (best_blocked == s_blocked &&
                           (s_blocked ? s->blocked_until < best->blocked_until
                                      : s->last_ms < best->last_ms));
            if (better) best = s;
        }
    }
    memset(best, 0, sizeof(*best));
    best->used = true;
    best->addr = addr;
    return best;
}

void tr_nearby_guard_bt_strike(tr_nearby_guard_t *g, int64_t now_ms) {
    int kept = 0;
    for (int i = 0; i < g->bt_strike_count; ++i) {
        if (now_ms - g->bt_strikes[i] < TR_NEARBY_GUARD_WINDOW_MS) {
            g->bt_strikes[kept++] = g->bt_strikes[i];
        }
    }
    if (kept == TR_NEARBY_BT_GLOBAL_STRIKES - 1) {
        g->bt_blocked_until = now_ms + TR_NEARBY_GUARD_WINDOW_MS;
        g->bt_strike_count = 0;
        return;
    }
    g->bt_strikes[kept] = now_ms;
    g->bt_strike_count = kept + 1;
}

bool tr_nearby_guard_bt_blocked(const tr_nearby_guard_t *g, int64_t now_ms) {
    return g->bt_blocked_until > now_ms;
}

void tr_nearby_guard_strike(tr_nearby_guard_t *g, uint32_t addr, int64_t now_ms) {
    if (tr_nearby_key_is_bluetooth(addr)) tr_nearby_guard_bt_strike(g, now_ms);
    tr_nearby_guard_slot_t *s = slot_for(g, addr, now_ms);
    s->last_ms = now_ms;
    int kept = 0;
    for (int i = 0; i < s->strike_count; ++i) {
        if (now_ms - s->strikes[i] < TR_NEARBY_GUARD_WINDOW_MS) s->strikes[kept++] = s->strikes[i];
    }
    if (kept == TR_NEARBY_GUARD_STRIKES - 1) {
        s->blocked_until = now_ms + TR_NEARBY_GUARD_WINDOW_MS;
        s->strike_count = 0;
        return;
    }
    s->strikes[kept] = now_ms;
    s->strike_count = kept + 1;
}

bool tr_nearby_guard_blocked(const tr_nearby_guard_t *g, uint32_t addr, int64_t now_ms) {
    if (tr_nearby_key_is_bluetooth(addr) && tr_nearby_guard_bt_blocked(g, now_ms)) return true;
    for (size_t i = 0; i < TR_NEARBY_GUARD_SLOTS; ++i) {
        const tr_nearby_guard_slot_t *s = &g->slots[i];
        if (s->used && s->addr == addr) return s->blocked_until > now_ms;
    }
    return false;
}

static void forget_old_failures(tr_nearby_pause_t *p, int64_t now_ms) {
    int kept = 0;
    for (int i = 0; i < p->failed_count; ++i) {
        if (now_ms - p->failed[i] < TR_NEARBY_GUARD_WINDOW_MS) p->failed[kept++] = p->failed[i];
    }
    p->failed_count = kept;
}

bool tr_nearby_pause_begin(tr_nearby_pause_t *p, int64_t now_ms) {
    forget_old_failures(p, now_ms);
    if (now_ms < p->until || p->failed_count + p->running >= TR_NEARBY_PAUSE_TRIES) return false;
    p->running++;
    return true;
}

bool tr_nearby_pause_end(tr_nearby_pause_t *p, bool failed, int64_t now_ms, int64_t longest_ms) {
    p->running--;
    if (!failed) return false;
    forget_old_failures(p, now_ms);
    p->failed[p->failed_count++] = now_ms; /* there is room: running ones were counted */
    if (p->failed_count < TR_NEARBY_PAUSE_TRIES) return false;
    bool again = p->length > 0 && now_ms - p->until < PAUSE_MEMORY_MS;
    p->length = again ? p->length * 2 : TR_NEARBY_GUARD_WINDOW_MS;
    if (p->length > longest_ms) p->length = longest_ms;
    p->until = now_ms + p->length;
    p->failed_count = 0;
    return true;
}

void tr_nearby_pause_forget(tr_nearby_pause_t *p) { *p = (tr_nearby_pause_t){.running = p->running}; }

static bool is_loopback(uint32_t addr) { return (ntohl(addr) >> 24) == 127; }

/* `depth`: a bridge may hold a bond, but a loop must end. */
static bool leads_to_hardware(const char *sysfs, const char *name, int depth) {
    char path[512];
    struct stat st;
    snprintf(path, sizeof(path), "%s/%s/device", sysfs, name);
    if (stat(path, &st) == 0) return true;
    snprintf(path, sizeof(path), "%s/%s/bridge", sysfs, name);
    bool group = stat(path, &st) == 0;
    snprintf(path, sizeof(path), "%s/%s/bonding", sysfs, name);
    group = group || stat(path, &st) == 0;
    if (!group || depth == 0) return false;
    snprintf(path, sizeof(path), "%s/%s", sysfs, name);
    DIR *dir = opendir(path);
    if (!dir) return false;
    bool found = false;
    for (const struct dirent *e; !found && (e = readdir(dir));) {
        found = strncmp(e->d_name, "lower_", 6) == 0 && leads_to_hardware(sysfs, e->d_name + 6, depth - 1);
    }
    closedir(dir);
    return found;
}

bool tr_nearby_is_lan(const char *sysfs, const char *name) {
    /* A second address of eth0 may be called "eth0:1". */
    char base[IF_NAMESIZE + 1];
    snprintf(base, sizeof(base), "%.*s", (int)strcspn(name, ":"), name);
    if (!base[0] || base[0] == '.' || strchr(base, '/')) return false;
#ifdef GHOSTDESK_TEST_HOOKS
    /* veth has no hardware behind it: the network test names its prefix. */
    const char *test = getenv("GHOSTDESK_TEST_LAN_IF");
    if (test && test[0] && strncmp(base, test, strlen(test)) == 0) return true;
#endif
    return leads_to_hardware(sysfs, base, 2);
}

/* An IPv4 address of an interface that leads to devices around us. */
static bool usable(const struct ifaddrs *a) {
    const unsigned need = IFF_UP | IFF_RUNNING;
    if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || (a->ifa_flags & need) != need ||
        (a->ifa_flags & IFF_POINTOPOINT)) {
        return false;
    }
    return (a->ifa_flags & IFF_LOOPBACK) || tr_nearby_is_lan("/sys/class/net", a->ifa_name);
}

static uint32_t ipv4(const struct sockaddr *sa) {
    return ((const struct sockaddr_in *)(const void *)sa)->sin_addr.s_addr;
}

size_t tr_nearby_own_nets(tr_nearby_net_t *out, size_t cap) {
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) != 0) return 0;
    size_t count = 0;
    for (const struct ifaddrs *a = list; a && count < cap; a = a->ifa_next) {
        if (!usable(a) || (a->ifa_flags & IFF_LOOPBACK) || !a->ifa_netmask) continue;
        uint32_t mask = ipv4(a->ifa_netmask);
        /* A single address, as VPNs have, is no network; no mask would be all of them. */
        if (mask == 0 || mask == UINT32_MAX) continue;
        out[count++] = (tr_nearby_net_t){.addr = ipv4(a->ifa_addr), .mask = mask};
    }
    freeifaddrs(list);
    return count;
}

bool tr_nearby_peer_allowed(uint32_t addr, const tr_nearby_net_t *nets, size_t count) {
    if (tr_nearby_key_is_bluetooth(addr)) return false;
    if (is_loopback(addr)) return true;
    if (!tr_nearby_ip_allowed(addr)) return false;
    for (size_t i = 0; i < count; ++i) {
        if (((addr ^ nets[i].addr) & nets[i].mask) == 0) return true;
    }
    return false;
}

#ifdef TR_NEARBY_TEST_HOOKS
static tr_nearby_net_t g_outer;

void tr_nearby_test_outer(uint32_t addr, uint32_t mask) { g_outer = (tr_nearby_net_t){.addr = addr, .mask = mask}; }
#endif

static size_t outer_nets(tr_nearby_t *n, tr_nearby_net_t *out, size_t cap) {
    size_t count = 0;
#ifdef TR_NEARBY_TEST_HOOKS
    if (g_outer.mask && count < cap) out[count++] = g_outer;
#endif
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < n->search->outer_count && count < cap; ++i) out[count++] = n->search->outer[i];
    pthread_mutex_unlock(&n->mu);
    return count;
}

size_t tr_nearby_dial_nets(tr_nearby_t *n, tr_nearby_net_t *out, size_t cap) {
    size_t count = tr_nearby_own_nets(out, cap);
    return count + outer_nets(n, out + count, cap - count);
}

bool tr_nearby_dial_allowed(tr_nearby_t *n, uint32_t addr) {
    tr_nearby_net_t nets[TR_NEARBY_NETS_MAX];
    return tr_nearby_peer_allowed(addr, nets, tr_nearby_dial_nets(n, nets, TR_NEARBY_NETS_MAX));
}

bool tr_nearby_in_outer(tr_nearby_t *n, uint32_t addr) {
    tr_nearby_net_t nets[4];
    size_t count = outer_nets(n, nets, 4);
    for (size_t i = 0; i < count; ++i) {
        if (((addr ^ nets[i].addr) & nets[i].mask) == 0) return true;
    }
    return false;
}

/* 100.64.0.0/10, in host byte order */
#ifdef TR_NEARBY_TEST_HOOKS
static uint32_t g_tailnet_net = 0x64400000u, g_tailnet_mask = 0xFFC00000u;

void tr_nearby_test_tailnet_range(uint32_t net, uint32_t mask) {
    g_tailnet_net = ntohl(net);
    g_tailnet_mask = ntohl(mask);
}
#else
static const uint32_t g_tailnet_net = 0x64400000u, g_tailnet_mask = 0xFFC00000u;
#endif

bool tr_nearby_in_tailnet_range(uint32_t addr) {
    return (ntohl(addr) & g_tailnet_mask) == g_tailnet_net;
}

bool tr_nearby_is_tailnet(uint32_t peer, uint32_t local, uint32_t own) {
    return own != 0 && local == own && tr_nearby_in_tailnet_range(own) &&
           tr_nearby_in_tailnet_range(peer);
}

/* The kernel notes the interface of the packet that completed an incoming connection. 0 when
 * it does not tell. */
static unsigned arrival_interface(int fd) {
    char space[CMSG_SPACE(sizeof(struct in_pktinfo))] __attribute__((aligned(__alignof__(struct cmsghdr))));
    int on = 1, off = 0;
    socklen_t len = sizeof(space);
    bool ok = setsockopt(fd, IPPROTO_IP, IP_PKTINFO, &on, sizeof(on)) == 0 &&
              getsockopt(fd, IPPROTO_IP, IP_PKTOPTIONS, space, &len) == 0;
    (void)setsockopt(fd, IPPROTO_IP, IP_PKTINFO, &off, sizeof(off));
    struct msghdr msg = {.msg_control = space, .msg_controllen = ok ? len : 0};
    const struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
    struct in_pktinfo info;
    if (!c || c->cmsg_level != IPPROTO_IP || c->cmsg_type != IP_PKTINFO || c->cmsg_len < CMSG_LEN(sizeof(info))) {
        return 0;
    }
    memcpy(&info, CMSG_DATA(c), sizeof(info));
    return (unsigned)info.ipi_ifindex;
}

bool tr_nearby_arrived_where(int fd, uint32_t own) {
    unsigned index = arrival_interface(fd);
    struct ifaddrs *list = NULL;
    if (index == 0 || getifaddrs(&list) != 0) return false;
    bool found = false;
    for (const struct ifaddrs *a = list; a && !found; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET || if_nametoindex(a->ifa_name) != index) continue;
        uint32_t held = ipv4(a->ifa_addr);
        /* All of 127/8 belongs to loopback, which only tests take for Tailscale. */
        found = held == own || (is_loopback(held) && is_loopback(own));
    }
    freeifaddrs(list);
    return found;
}

/* Loopback, or an address of one of the networks that count */
static bool is_own(uint32_t addr) {
    tr_nearby_net_t nets[TR_NEARBY_NETS_MAX];
    size_t count = tr_nearby_own_nets(nets, TR_NEARBY_NETS_MAX);
    for (size_t i = 0; i < count; ++i) {
        if (nets[i].addr == addr) return true;
    }
    return is_loopback(addr);
}

/* A VPN can own the multicast route: then the first real interface is used. */
void tr_nearby_local_address(char *out, size_t cap) {
    out[0] = '\0';
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons(5353)};
    inet_pton(AF_INET, "224.0.0.251", &sa.sin_addr);
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    socklen_t len = sizeof(sa);
    bool ok = fd >= 0 && connect(fd, (const struct sockaddr *)&sa, sizeof(sa)) == 0 &&
              getsockname(fd, (struct sockaddr *)&sa, &len) == 0 &&
              tr_nearby_ip_allowed(sa.sin_addr.s_addr) && is_own(sa.sin_addr.s_addr);
    if (fd >= 0) close(fd);
    if (ok) {
        inet_ntop(AF_INET, &sa.sin_addr, out, (socklen_t)cap);
        return;
    }
    struct ifaddrs *list = NULL;
    if (getifaddrs(&list) != 0) return;
    bool found = false;
    for (const struct ifaddrs *a = list; a && !found; a = a->ifa_next) {
        if (!usable(a) || !(a->ifa_flags & IFF_MULTICAST)) continue;
        struct in_addr addr = {.s_addr = ipv4(a->ifa_addr)};
        if (!tr_nearby_ip_allowed(addr.s_addr)) continue;
        inet_ntop(AF_INET, &addr, out, (socklen_t)cap);
        /* Loopback has multicast only when someone turned it on, as our tests do:
         * it serves when nothing else does. */
        found = !(a->ifa_flags & IFF_LOOPBACK);
    }
    freeifaddrs(list);
}
