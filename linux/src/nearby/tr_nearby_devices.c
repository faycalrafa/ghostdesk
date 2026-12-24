#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include "mdns/tr_mdns.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define SERVICE "_ghostdesk-share._tcp.local"
#define DEVICE_TTL_MS 60000
#define PROBE_MS 1000
#define DISCOVERY_TICK_MS 5000
/* Of all listed ones, so that one computer cannot push out the others. */
#define DEVICES_PER_ADDRESS 8

/* ---- device list ---- */

static void remove_device_locked(tr_nearby_t *n, size_t i) {
    n->device_count--;
    memmove(&n->devices[i], &n->devices[i + 1], (n->device_count - i) * sizeof(n->devices[0]));
}

static size_t device_index_locked(const tr_nearby_t *n, const char *id) {
    size_t i = 0;
    while (i < n->device_count && strcmp(n->devices[i].found.id, id) != 0) i++;
    return i;
}

/* How many devices besides the one at `index` are listed at this address. */
static size_t others_at_locked(const tr_nearby_t *n, size_t index, const char *ip) {
    size_t count = 0;
    for (size_t i = 0; i < n->device_count; ++i) {
        count += i != index && strcmp(n->devices[i].found.ip, ip) == 0;
    }
    return count;
}

/* Only the address a device is listed at may change its entry. Anybody could say
 * goodbye in its name, or claim that it moved: that counts once a check finds the old
 * address silent. */
static void believe_locked(tr_nearby_t *n, size_t i, const tr_mdns_found_t *f) {
    tr_nearby_seen_t *d = &n->devices[i];
    if (strcmp(d->found.ip, f->ip) != 0) {
        d->claim = *f;
        d->claimed = true;
    } else if (f->gone) {
        remove_device_locked(n, i);
    } else {
        d->found = *f;
        d->seen_ms = tr_nearby_now_ms();
    }
}

/* Browsing also hears this computer: our own id is dropped. */
static void on_found(void *user, const tr_mdns_found_t *f) {
    tr_nearby_t *n = user;
    char code[TR_NEARBY_CODE_LEN + 1];
    if (!tr_nearby_code(f->id, code) || strcmp(f->id, n->identity.id) == 0) return;
    struct in_addr addr = {0};
    tr_nearby_net_t nets[TR_NEARBY_NETS_MAX];
    bool usable = !f->gone && f->port != 0 && inet_pton(AF_INET, f->ip, &addr) == 1 &&
                  tr_nearby_ip_allowed(addr.s_addr) &&
                  tr_nearby_peer_allowed(addr.s_addr, nets,
                                         tr_nearby_own_nets(nets, TR_NEARBY_NETS_MAX));
    bool loopback = (ntohl(addr.s_addr) >> 24) == 127;

    pthread_mutex_lock(&n->mu);
    size_t i = device_index_locked(n, f->id);
    bool listed = i < n->device_count;
    bool welcome = usable && (!loopback || n->on_loopback) && i < TR_NEARBY_DEVICES_MAX &&
                   others_at_locked(n, i, f->ip) < DEVICES_PER_ADDRESS;
    if (listed && (f->gone || welcome)) {
        believe_locked(n, i, f);
    } else if (welcome) {
        n->devices[n->device_count++] = (tr_nearby_seen_t){.found = *f, .seen_ms = tr_nearby_now_ms()};
    }
    pthread_mutex_unlock(&n->mu);
}

size_t tr_nearby_devices(tr_nearby_t *n, tr_nearby_device_t *out, size_t cap) {
    pthread_mutex_lock(&n->mu);
    size_t count = n->device_count < cap ? n->device_count : cap;
    for (size_t i = 0; i < count; ++i) {
        const tr_mdns_found_t *f = &n->devices[i].found;
        snprintf(out[i].id, sizeof(out[i].id), "%s", f->id);
        snprintf(out[i].name, sizeof(out[i].name), "%s", f->name);
        snprintf(out[i].type, sizeof(out[i].type), "%s", f->type);
    }
    pthread_mutex_unlock(&n->mu);
    return count;
}

/* Checks one device that was not heard for a while, or about which another address
 * said something: a sleeping phone may miss questions and still accept connections.
 * False when there was none to check. */
static bool check_one_silent_device(tr_nearby_t *n) {
    int64_t now = tr_nearby_now_ms();
    tr_nearby_seen_t dev;
    bool found = false;
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < n->device_count && !found; ++i) {
        const tr_nearby_seen_t *d = &n->devices[i];
        /* False claims must not make this computer knock without end. */
        found = d->seen_ms <= now - DEVICE_TTL_MS ||
                (d->claimed && now - d->checked_ms >= DISCOVERY_TICK_MS);
        if (found) dev = *d;
    }
    pthread_mutex_unlock(&n->mu);
    if (!found) return false;

    int64_t deadline = tr_nearby_now_ms() + PROBE_MS;
    tr_nearby_tls_t t = {.fd = -1, .stop_fd = {n->stop_fd, -1}};
    bool answers =
        tr_nearby_tcp_connect(&t, dev.found.ip, dev.found.port, deadline) == TR_NEARBY_IO_OK;
    tr_nearby_tls_close(&t, false);

    pthread_mutex_lock(&n->mu);
    size_t i = device_index_locked(n, dev.found.id);
    if (i < n->device_count) {
        tr_nearby_seen_t *d = &n->devices[i];
        bool heard = d->seen_ms != dev.seen_ms; /* meanwhile, from its own address */
        bool moved = d->claimed && !d->claim.gone &&
                     others_at_locked(n, i, d->claim.ip) < DEVICES_PER_ADDRESS;
        d->checked_ms = tr_nearby_now_ms();
        if (answers || heard) {
            d->claimed = false;
            if (answers) d->seen_ms = d->checked_ms;
        } else if (moved) {
            *d = (tr_nearby_seen_t){.found = d->claim, .seen_ms = d->checked_ms, .checked_ms = d->checked_ms};
        } else {
            remove_device_locked(n, i);
        }
    }
    pthread_mutex_unlock(&n->mu);
    return true;
}

#ifdef TR_NEARBY_TEST_HOOKS
void tr_nearby_test_add_device(tr_nearby_t *n, const char *id, const char *name, const char *ip,
                               uint16_t port) {
    tr_mdns_found_t f = {.type = "desktop", .port = port};
    snprintf(f.id, sizeof(f.id), "%s", id);
    snprintf(f.name, sizeof(f.name), "%s", name);
    snprintf(f.ip, sizeof(f.ip), "%s", ip);
    pthread_mutex_lock(&n->mu);
    n->on_loopback = true;
    pthread_mutex_unlock(&n->mu);
    on_found(n, &f);
}

void tr_nearby_test_goodbye(tr_nearby_t *n, const char *id, const char *ip) {
    tr_mdns_found_t f = {.gone = true};
    snprintf(f.id, sizeof(f.id), "%s", id);
    snprintf(f.ip, sizeof(f.ip), "%s", ip);
    on_found(n, &f);
}

void tr_nearby_test_check(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < n->device_count; ++i) n->devices[i].checked_ms = INT64_MIN / 2;
    pthread_mutex_unlock(&n->mu);
    while (check_one_silent_device(n)) {
    }
}

void tr_nearby_test_idle(tr_nearby_t *n, int ms) { n->idle_ms = ms; }

void tr_nearby_test_expire(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; i < n->device_count; ++i) n->devices[i].seen_ms -= DEVICE_TTL_MS;
    pthread_mutex_unlock(&n->mu);
    while (check_one_silent_device(n)) {
    }
}
#endif

/* ---- discovery ---- */

static tr_mdns_t *announce(const tr_nearby_t *n, const char *ip, uint16_t port) {
    tr_mdns_config_t c = {.port = port, .txt_count = 4};
    snprintf(c.display_name, sizeof(c.display_name), "%s", n->name);
    snprintf(c.host_ip, sizeof(c.host_ip), "%s", ip);
    snprintf(c.service, sizeof(c.service), SERVICE);
    snprintf(c.instance, sizeof(c.instance), "GhostDesk %s", n->identity.id);
    snprintf(c.txt[0], sizeof(c.txt[0]), "v=1");
    snprintf(c.txt[1], sizeof(c.txt[1]), "id=%s", n->identity.id);
    snprintf(c.txt[2], sizeof(c.txt[2]), "name=%s", n->name);
    snprintf(c.txt[3], sizeof(c.txt[3]), "type=desktop");
    return tr_mdns_start(&c);
}

/* Follows visibility and address changes, and drops devices that went away. */
void *tr_nearby_discovery_main(void *arg) {
    tr_nearby_t *n = arg;
    char ip[INET_ADDRSTRLEN] = "";
    uint16_t own_port = 0; /* of `own` */
    tr_mdns_t *own = NULL;
    tr_mdns_browse_t *browse = NULL;
    for (;;) {
        char now_ip[INET_ADDRSTRLEN];
        tr_nearby_local_address(now_ip, sizeof(now_ip));
        if (strcmp(ip, now_ip) != 0) {
            tr_mdns_stop(own);
            tr_mdns_browse_stop(browse);
            own = NULL;
            browse = NULL;
            memcpy(ip, now_ip, sizeof(ip));
        }
        pthread_mutex_lock(&n->mu);
        uint16_t port = n->visible ? n->port : 0; /* 0 also until the listener is open */
        n->on_loopback = strncmp(ip, "127.", 4) == 0;
        pthread_mutex_unlock(&n->mu);
        if (ip[0] && !browse) browse = tr_mdns_browse_start(SERVICE, ip, on_found, n);
        if (own && port != own_port) {
            tr_mdns_stop(own);
            own = NULL;
        }
        if (ip[0] && port != 0 && !own) {
            own = announce(n, ip, port);
            own_port = port;
        }
        bool more = check_one_silent_device(n);
        struct pollfd p[2] = {{.fd = n->stop_fd, .events = POLLIN},
                              {.fd = n->wake_fd, .events = POLLIN}};
        (void)poll(p, 2, more ? 0 : DISCOVERY_TICK_MS);
        if (p[0].revents) break;
        if (p[1].revents) {
            uint64_t drained;
            ssize_t ignored = read(n->wake_fd, &drained, sizeof(drained));
            (void)ignored;
        }
    }
    tr_mdns_stop(own);
    tr_mdns_browse_stop(browse);
    tr_nearby_worker_done(n);
    return NULL;
}
