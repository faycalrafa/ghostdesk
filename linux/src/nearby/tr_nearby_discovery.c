#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"
#include "tr_nearby_beacon.h"
#include "lo_reach.h"
#include "tr_settings.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* Finds devices on every own network: mDNS, the beacon, and a search (contract R1). */

#define SERVICE "_ghostdesk-share._tcp.local"
#define DISCOVERY_TICK_MS 5000
#define NETS_MAX TR_NEARBY_SEARCH_NETS
#define BEACON_EVERY_MS 20000
#define BEACONS_PER_WAKE 32
#define SCAN_AFTER_MS 1000
#define SCAN_AGAIN_MS (10 * 60 * 1000)
#define TRACE_WAIT_MS 1000

static const int k_burst_ms[] = {100, 500, 2000};

#ifdef TR_NEARBY_TEST_HOOKS
static bool g_loopback, g_mdns = true, g_beacon = true;
static uint16_t g_scan_port = TR_NEARBY_DEFAULT_PORT;

void tr_nearby_test_discovery(bool loopback, bool mdns, bool beacon, uint16_t scan_port) {
    g_loopback = loopback;
    g_mdns = mdns;
    g_beacon = beacon;
    g_scan_port = scan_port;
}
#else
static const bool g_loopback = false, g_mdns = true, g_beacon = true;
static const uint16_t g_scan_port = TR_NEARBY_DEFAULT_PORT;
#endif

/* One network. Its place stays while a browser holds a pointer to it. */
typedef struct {
    tr_nearby_t *n;
    uint32_t addr, mask; /* addr 0: free */
    tr_mdns_t *own;
    tr_mdns_browse_t *browse;
    int beacon_fd;
    tr_nearby_searched_t *seen; /* in n->search */
} net_t;

typedef struct {
    tr_nearby_t *n;
    uint32_t addr[NETS_MAX], mask[NETS_MAX];
    size_t count;
} job_t;

static bool is_loopback(uint32_t addr) { return (ntohl(addr) >> 24) == 127; }

bool tr_nearby_discovery_wants(uint32_t addr, uint32_t mask, const char *ip) {
    struct in_addr in;
    return inet_pton(AF_INET, ip, &in) == 1 && (is_loopback(in.s_addr) || ((in.s_addr ^ addr) & mask) == 0);
}

static void on_found(void *user, const tr_mdns_found_t *f) {
    const net_t *net = user;
    tr_nearby_t *n = net->n;
    struct in_addr in;
    if (!tr_nearby_discovery_wants(net->addr, net->mask, f->ip)) return;
    if (!f->gone && strcmp(f->id, n->identity.id) != 0 && inet_pton(AF_INET, f->ip, &in) == 1) {
        pthread_mutex_lock(&n->mu);
        tr_nearby_search_count_locked(n, in.s_addr, TR_NEARBY_BY_MDNS);
        pthread_mutex_unlock(&n->mu);
    }
    tr_nearby_found(n, f);
}

/* The own networks; without one, loopback when that is where the multicast goes, as before. */
static size_t read_nets(tr_nearby_net_t out[NETS_MAX]) {
    tr_nearby_net_t all[TR_NEARBY_NETS_MAX];
    size_t found = g_loopback ? 0 : tr_nearby_own_nets(all, TR_NEARBY_NETS_MAX), count = 0;
    for (size_t i = 0; i < found && count < NETS_MAX; ++i) {
        size_t k = 0;
        while (k < count && out[k].addr != all[i].addr) k++;
        if (k == count) out[count++] = all[i];
    }
    if (count) return count;
    char ip[INET_ADDRSTRLEN] = "127.0.0.1";
    if (!g_loopback) tr_nearby_local_address(ip, sizeof(ip));
    struct in_addr in;
    if (inet_pton(AF_INET, ip, &in) != 1 || !is_loopback(in.s_addr)) return 0;
    out[0] = (tr_nearby_net_t){.addr = in.s_addr, .mask = htonl(0xFF000000u)};
    return 1;
}

static void interface_of(uint32_t addr, char out[IF_NAMESIZE]) {
    struct ifaddrs *list = NULL;
    snprintf(out, IF_NAMESIZE, "%s", is_loopback(addr) ? "lo" : "");
    if (getifaddrs(&list) != 0) return;
    for (const struct ifaddrs *a = list; a; a = a->ifa_next) {
        if (!a->ifa_addr || a->ifa_addr->sa_family != AF_INET) continue;
        if (((const struct sockaddr_in *)(const void *)a->ifa_addr)->sin_addr.s_addr != addr) continue;
        snprintf(out, IF_NAMESIZE, "%s", a->ifa_name);
    }
    freeifaddrs(list);
}

/* The record of this network: the one it had before, a new one, or that of one that left. */
static tr_nearby_searched_t *record_for(tr_nearby_t *n, uint32_t addr) {
    char name[IF_NAMESIZE];
    interface_of(addr, name);
    uint32_t net = addr & htonl(0xFFFFFF00u);
    tr_nearby_searched_t *same = NULL, *unused = NULL, *gone = NULL;
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < NETS_MAX; ++i) {
        tr_nearby_searched_t *s = &n->search->nets[i];
        if (s->present) continue;
        if (s->net == net && strcmp(s->interface, name) == 0) same = s;
        else if (!s->net) unused = s;
        else gone = s;
    }
    tr_nearby_searched_t *s = same ? same : unused ? unused : gone;
    if (s) {
        if (s != same) *s = (tr_nearby_searched_t){0};
        memset(s->heard, 0, sizeof(s->heard));
        s->present = true;
        s->net = net;
        memcpy(s->interface, name, sizeof(name));
    }
    pthread_mutex_unlock(&n->mu);
    return s;
}

static void close_net(tr_nearby_t *n, net_t *net) {
    tr_mdns_stop(net->own);
    tr_mdns_browse_stop(net->browse);
    tr_nearby_beacon_close(net->beacon_fd);
    if (net->seen) {
        pthread_mutex_lock(&n->mu);
        net->seen->present = false;
        pthread_mutex_unlock(&n->mu);
    }
    *net = (net_t){.beacon_fd = -1};
}

/* Opens what is new and closes what is gone. True when something was opened. */
static bool follow_nets(tr_nearby_t *n, net_t nets[NETS_MAX]) {
    tr_nearby_net_t now[NETS_MAX];
    size_t count = read_nets(now);
    for (size_t i = 0; i < NETS_MAX; ++i) {
        size_t k = 0;
        while (k < count && (now[k].addr != nets[i].addr || now[k].mask != nets[i].mask)) k++;
        if (nets[i].addr && k == count) close_net(n, &nets[i]);
    }
    bool opened = false;
    for (size_t k = 0; k < count; ++k) {
        size_t i = 0;
        while (i < NETS_MAX && nets[i].addr != now[k].addr) i++;
        if (i < NETS_MAX) continue;
        for (i = 0; i < NETS_MAX && nets[i].addr; ++i) {
        }
        if (i == NETS_MAX) break;
        net_t *net = &nets[i];
        *net = (net_t){.n = n, .addr = now[k].addr, .mask = now[k].mask, .beacon_fd = -1};
        net->seen = record_for(n, net->addr);
        char ip[INET_ADDRSTRLEN] = "";
        struct in_addr in = {.s_addr = net->addr};
        (void)inet_ntop(AF_INET, &in, ip, sizeof(ip));
        if (g_mdns) net->browse = tr_mdns_browse_start(SERVICE, ip, on_found, net);
        if (g_beacon) net->beacon_fd = tr_nearby_beacon_open(net->addr);
        opened = true;
    }
    return opened;
}

static void hear_beacons(tr_nearby_t *n, const net_t *net) {
    char id[33];
    uint16_t port;
    uint32_t from;
    for (int i = 0; i < BEACONS_PER_WAKE && tr_nearby_beacon_read(net->beacon_fd, id, &port, &from); ++i) {
        if (!port || strcmp(id, n->identity.id) == 0) continue;
        if (!is_loopback(from) && ((from ^ net->addr) & net->mask) != 0) continue;
        pthread_mutex_lock(&n->mu);
        tr_nearby_search_count_locked(n, from, TR_NEARBY_BY_BEACON);
        pthread_mutex_unlock(&n->mu);
        tr_nearby_mesh_hint(n, from, port);
    }
}

/* Has a device of this network been listed? With the lock held. */
static bool answered_locked(const tr_nearby_t *n, const net_t *net) {
    for (size_t i = 0; i < n->device_count; ++i) {
        const tr_nearby_route_t *lan = &n->devices[i].routes[TR_NEARBY_LAN];
        struct in_addr in;
        if (lan->port && inet_pton(AF_INET, lan->ip, &in) == 1 && ((in.s_addr ^ net->addr) & net->mask) == 0) {
            return true;
        }
    }
    return false;
}

static void *scan_main(void *arg) {
    job_t *job = arg;
    tr_nearby_t *n = job->n;
    for (size_t i = 0; i < job->count; ++i) (void)tr_nearby_scan_net(n, job->addr[i], job->mask[i], g_scan_port);
    free(job);
    pthread_mutex_lock(&n->mu);
    n->search->scanning = false;
    pthread_mutex_unlock(&n->mu);
    uint64_t one = 1; /* a search by hand may wait */
    ssize_t ignored = write(n->wake_fd, &one, sizeof(one));
    (void)ignored;
    tr_nearby_worker_done(n);
    return NULL;
}

/* `all`: by hand. Otherwise only networks that showed nothing and were not searched lately. */
static void start_scan(tr_nearby_t *n, const net_t nets[NETS_MAX], bool all) {
    job_t *job = calloc(1, sizeof(*job));
    if (!job) return;
    job->n = n;
    int64_t now = tr_nearby_now_ms();
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < NETS_MAX; ++i) {
        const net_t *net = &nets[i];
        tr_nearby_searched_t *s = net->addr ? net->seen : NULL;
        if (!s) continue;
        if (!all && ((s->scanned_ms && now - s->scanned_ms < SCAN_AGAIN_MS) || answered_locked(n, net))) continue;
        s->scanned_ms = now;
        memset(s->heard[TR_NEARBY_BY_SEARCH], 0, sizeof(s->heard[0]));
        job->addr[job->count] = net->addr;
        job->mask[job->count++] = net->mask;
    }
    bool run = job->count > 0;
    n->search->scanning = run;
    pthread_mutex_unlock(&n->mu);
    if (run && tr_nearby_spawn(n, scan_main, job)) return;
    pthread_mutex_lock(&n->mu);
    n->search->scanning = false;
    pthread_mutex_unlock(&n->mu);
    free(job);
}

/* Finds the networks behind the router (R2) and searches them once. */
static void *outer_main(void *arg) {
    tr_nearby_t *n = arg;
    uint32_t routers[TR_NEARBY_OUTER_MAX];
    int found = tr_settings_load_look_behind() && !g_loopback ? lo_trace_outer(routers, TRACE_WAIT_MS) : 0;
    tr_nearby_net_t own[TR_NEARBY_NETS_MAX], outer[TR_NEARBY_OUTER_MAX];
    size_t own_count = tr_nearby_own_nets(own, TR_NEARBY_NETS_MAX), count = 0;
    for (int i = 0; i < found; ++i) {
        bool mine = false;
        for (size_t k = 0; k < own_count; ++k) mine = mine || ((routers[i] ^ own[k].addr) & own[k].mask) == 0;
        uint32_t mask = htonl(0xFFFFFF00u), net = routers[i] & mask;
        if (!mine && !(count && outer[0].addr == net)) outer[count++] = (tr_nearby_net_t){.addr = net, .mask = mask};
    }
    pthread_mutex_lock(&n->mu);
    memcpy(n->search->outer, outer, count * sizeof(outer[0]));
    n->search->outer_count = count;
    pthread_mutex_unlock(&n->mu);
    /* From .0, which the search leaves out, so that the router is asked too. */
    for (size_t i = 0; i < count; ++i) (void)tr_nearby_scan_net(n, outer[i].addr, outer[i].mask, g_scan_port);
    pthread_mutex_lock(&n->mu);
    n->search->tracing = false;
    pthread_mutex_unlock(&n->mu);
    tr_nearby_worker_done(n);
    return NULL;
}

static void start_outer(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    bool run = !n->search->tracing;
    n->search->tracing = true;
    pthread_mutex_unlock(&n->mu);
    if (!run || tr_nearby_spawn(n, outer_main, n)) return;
    pthread_mutex_lock(&n->mu);
    n->search->tracing = false;
    pthread_mutex_unlock(&n->mu);
}

/* Tells at once that an address or an interface changed; -1: the 5 s look has to do. */
static int open_changes(void) {
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_ROUTE);
    struct sockaddr_nl sa = {.nl_family = AF_NETLINK, .nl_groups = RTMGRP_IPV4_IFADDR | RTMGRP_LINK};
    if (fd >= 0 && bind(fd, (const struct sockaddr *)&sa, sizeof(sa)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void drain(int fd) {
    char buf[4096];
    for (int i = 0; i < 64 && read(fd, buf, sizeof(buf)) > 0; ++i) {
    }
}

/* Follows visibility, who may ask, and address changes, and drops devices that went away. */
void *tr_nearby_discovery_main(void *arg) {
    tr_nearby_t *n = arg;
    net_t nets[NETS_MAX];
    for (size_t i = 0; i < NETS_MAX; ++i) nets[i] = (net_t){.beacon_fd = -1};
    uint16_t own_port = 0; /* of the announcements */
    bool own_anonymous = false;
    char own_user[64] = "";
    int changes = open_changes();
    int64_t burst_ms = 0, beacon_ms = 0, scan_ms = 0; /* when it began, and the next ones; 0: none */
    size_t burst = 0;
    for (;;) {
        bool changed = follow_nets(n, nets);
        bool loopback = false;
        for (size_t i = 0; i < NETS_MAX; ++i) loopback = loopback || (nets[i].addr && is_loopback(nets[i].addr));
        pthread_mutex_lock(&n->mu);
        uint16_t port = n->visible ? n->port : 0; /* 0 also until the listener is open */
        n->on_loopback = loopback;
        bool by_hand = n->search->now && !n->search->scanning;
        if (by_hand) n->search->now = false;
        bool scanning = n->search->scanning;
        pthread_mutex_unlock(&n->mu);
        bool anonymous = n->trust && tr_nearby_trust_who(n->trust) == TR_NEARBY_WHO_PAIRED;
        char user[64] = ""; /* named only when everybody may see us */
        if (n->trust && tr_nearby_trust_who(n->trust) == TR_NEARBY_WHO_EVERYONE) tr_nearby_own_user(n, user);
        bool appeared = port != 0 && own_port == 0;
        bool stale = port != own_port || anonymous != own_anonymous || strcmp(user, own_user) != 0;
        own_port = port;
        own_anonymous = anonymous;
        memcpy(own_user, user, sizeof(own_user));
        for (size_t i = 0; i < NETS_MAX; ++i) {
            net_t *net = &nets[i];
            if (stale) {
                tr_mdns_stop(net->own);
                net->own = NULL;
            }
            if (g_mdns && net->addr && port != 0 && !net->own) {
                char ip[INET_ADDRSTRLEN] = "";
                struct in_addr in = {.s_addr = net->addr};
                (void)inet_ntop(AF_INET, &in, ip, sizeof(ip));
                net->own = tr_nearby_announce(n, SERVICE, ip, port, anonymous, user);
            }
        }

        int64_t now = tr_nearby_now_ms();
        if (changed || appeared || by_hand) {
            burst_ms = now;
            burst = 0;
            beacon_ms = now + k_burst_ms[0];
        }
        if (changed) scan_ms = now + SCAN_AFTER_MS;
        if (changed || by_hand) start_outer(n);
        if (port != 0 && beacon_ms && now >= beacon_ms) {
            for (size_t i = 0; i < NETS_MAX; ++i) {
                if (nets[i].addr) tr_nearby_beacon_send(nets[i].beacon_fd, n->identity.id, port);
            }
            beacon_ms = ++burst < sizeof(k_burst_ms) / sizeof(k_burst_ms[0]) ? burst_ms + k_burst_ms[burst]
                                                                            : now + BEACON_EVERY_MS;
        }
        if (by_hand) {
            start_scan(n, nets, true);
        } else if (scan_ms && now >= scan_ms && !scanning) {
            scan_ms = 0;
            start_scan(n, nets, false);
        }

        bool more = tr_nearby_check_silent(n);
        more = tr_nearby_mesh_tick_lan(n) || more;

        now = tr_nearby_now_ms();
        int64_t wait = DISCOVERY_TICK_MS;
        if (port != 0 && beacon_ms && beacon_ms - now < wait) wait = beacon_ms - now;
        if (scan_ms && scan_ms > now && scan_ms - now < wait) wait = scan_ms - now;
        struct pollfd p[3 + NETS_MAX] = {{.fd = n->stop_fd, .events = POLLIN},
                                         {.fd = n->wake_fd, .events = POLLIN},
                                         {.fd = changes, .events = POLLIN}};
        for (size_t i = 0; i < NETS_MAX; ++i) p[3 + i] = (struct pollfd){.fd = nets[i].beacon_fd, .events = POLLIN};
        (void)poll(p, 3 + NETS_MAX, more || wait < 0 ? 0 : (int)wait);
        if (p[0].revents) break;
        if (p[1].revents) {
            uint64_t drained;
            ssize_t ignored = read(n->wake_fd, &drained, sizeof(drained));
            (void)ignored;
        }
        if (p[2].revents) drain(changes);
        for (size_t i = 0; i < NETS_MAX; ++i) {
            if (p[3 + i].revents) hear_beacons(n, &nets[i]);
        }
    }
    for (size_t i = 0; i < NETS_MAX; ++i) close_net(n, &nets[i]);
    if (changes >= 0) close(changes);
    tr_nearby_worker_done(n);
    return NULL;
}
