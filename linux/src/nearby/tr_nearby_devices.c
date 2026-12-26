#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include "mdns/tr_mdns.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/eventfd.h>
#include <unistd.h>

#define SERVICE "_ghostdesk-share._tcp.local"
#define DEVICE_TTL_MS 60000
#define PROBE_MS 1000
#define DISCOVERY_TICK_MS 5000
/* Of all listed ones, so that one computer cannot push out the others. */
#define DEVICES_PER_ADDRESS 8
#define MISSES_MAX 2

/* ---- device list ---- */

static void remove_device_locked(tr_nearby_t *n, size_t i) {
    n->device_count--;
    memmove(&n->devices[i], &n->devices[i + 1], (n->device_count - i) * sizeof(n->devices[0]));
}

/* False when that was its last route: then the device is gone, and others have moved up. */
static bool drop_route_locked(tr_nearby_t *n, size_t i, int route) {
    tr_nearby_seen_t *d = &n->devices[i];
    d->routes[route] = (tr_nearby_route_t){0};
    if (route == TR_NEARBY_LAN) d->claimed = false;
    for (int k = 0; k < TR_NEARBY_ROUTES; ++k) {
        if (tr_nearby_route_present(&d->routes[k], k)) return true;
    }
    remove_device_locked(n, i);
    return false;
}

static size_t device_index_locked(const tr_nearby_t *n, const char *id) {
    size_t i = 0;
    while (i < n->device_count && strcmp(n->devices[i].found.id, id) != 0) i++;
    return i;
}

static bool is_at(const tr_nearby_route_t *r, const char *ip) {
    return r->port != 0 && strcmp(r->ip, ip) == 0;
}

/* How many devices besides the one at `index` are listed at this address. */
static size_t others_at_locked(const tr_nearby_t *n, size_t index, const char *ip) {
    size_t count = 0;
    for (size_t i = 0; i < n->device_count; ++i) {
        const tr_nearby_route_t *r = n->devices[i].routes;
        count += i != index && (is_at(&r[TR_NEARBY_LAN], ip) || is_at(&r[TR_NEARBY_DIRECT], ip) ||
                                is_at(&r[TR_NEARBY_TAILNET], ip));
    }
    return count;
}

/* What the trust store knows. Read before taking the lock. */
typedef struct {
    tr_nearby_paired_t paired[TR_NEARBY_PAIRED_MAX]; /* with the names they were paired with */
    size_t count;
    char removed[TR_NEARBY_PAIRED_MAX][TR_NEARBY_ID_LEN + 1];
    size_t removed_count;
    tr_nearby_friend_t friends[TR_NEARBY_FRIENDS_MAX];
    size_t friend_count;
} names_t;

static void read_names(tr_nearby_t *n, names_t *names) {
    names->count = n->trust ? tr_nearby_trust_list(n->trust, names->paired) : 0;
    names->removed_count = n->trust ? tr_nearby_trust_removed_list(n->trust, names->removed) : 0;
    names->friend_count = tr_nearby_friends_list(n->friends, names->friends);
}

/* A paired device keeps its stored name, whatever it calls itself now. */
static void use_names_locked(tr_nearby_t *n, const names_t *names) {
    for (size_t i = 0; i < names->count; ++i) {
        size_t at = device_index_locked(n, names->paired[i].id);
        if (at == n->device_count) continue;
        tr_mdns_found_t *f = &n->devices[at].found;
        snprintf(f->name, sizeof(f->name), "%s", names->paired[i].name);
        if (names->paired[i].user[0]) memcpy(f->user, names->paired[i].user, sizeof(f->user));
    }
}

static bool is_named(const names_t *names, const char *id) {
    size_t i = 0;
    while (i < names->count && strcmp(names->paired[i].id, id) != 0) i++;
    return i < names->count;
}

static bool is_removed(const names_t *names, const char *id) {
    size_t i = 0;
    while (i < names->removed_count && strcmp(names->removed[i], id) != 0) i++;
    return i < names->removed_count;
}
static bool is_befriended(const names_t *names, const char *id) {
    size_t i = 0;
    while (i < names->friend_count && strcmp(names->friends[i].id, id) != 0) i++;
    return i < names->friend_count;
}

static bool mismatched_locked(const tr_nearby_t *n, const char *id) {
    size_t i = 0;
    while (i < n->candidate_count && strcmp(n->candidates[i].id, id) != 0) i++;
    return i < n->candidate_count && n->candidates[i].mismatch;
}
static size_t copy_devices_locked(const tr_nearby_t *n, const names_t *names, tr_nearby_device_t *out, size_t cap) {
    size_t count = n->device_count < cap ? n->device_count : cap;
    for (size_t i = 0; i < count; ++i) {
        const tr_mdns_found_t *f = &n->devices[i].found;
        snprintf(out[i].id, sizeof(out[i].id), "%s", f->id);
        snprintf(out[i].name, sizeof(out[i].name), "%s", f->name);
        snprintf(out[i].type, sizeof(out[i].type), "%s", f->type);
        const tr_nearby_route_t *r = n->devices[i].routes;
        int best = -1;
        for (int k = 0; k < TR_NEARBY_ROUTES && best < 0; ++k) best = tr_nearby_route_present(&r[k], k) ? k : -1;
        out[i].via_direct = best == TR_NEARBY_DIRECT;
        out[i].via_tailnet = best == TR_NEARBY_TAILNET;
        out[i].via_bluetooth = best == TR_NEARBY_BLUETOOTH;
        out[i].paired = is_named(names, f->id);
        out[i].friend_ = !out[i].paired && is_befriended(names, f->id);
        snprintf(out[i].user, sizeof(out[i].user), "%s", f->user);
        out[i].tv = strcmp(f->form, "tv") == 0;
        snprintf(out[i].address, sizeof(out[i].address), "%s",
                 r[TR_NEARBY_LAN].port ? r[TR_NEARBY_LAN].ip : r[TR_NEARBY_DIRECT].port ? r[TR_NEARBY_DIRECT].ip : "");
        snprintf(out[i].tailnet_address, sizeof(out[i].tailnet_address), "%s",
                 r[TR_NEARBY_TAILNET].port ? r[TR_NEARBY_TAILNET].ip : "");
        out[i].mismatch = !out[i].paired && mismatched_locked(n, f->id);
        out[i].removed = is_removed(names, f->id);
    }
    return count;
}

size_t tr_nearby_devices(tr_nearby_t *n, tr_nearby_device_t *out, size_t cap) {
    names_t names;
    read_names(n, &names);
    pthread_mutex_lock(&n->mu);
    use_names_locked(n, &names);
    size_t count = copy_devices_locked(n, &names, out, cap);
    pthread_mutex_unlock(&n->mu);
    return count;
}

/* Pairing and removal are reported on their own. */
static bool same_device(const tr_nearby_device_t *a, const tr_nearby_device_t *b) {
    return strcmp(a->id, b->id) == 0 && strcmp(a->name, b->name) == 0 && strcmp(a->type, b->type) == 0 &&
           a->via_direct == b->via_direct && a->via_tailnet == b->via_tailnet && a->via_bluetooth == b->via_bluetooth &&
           strcmp(a->user, b->user) == 0 && strcmp(a->address, b->address) == 0 &&
           strcmp(a->tailnet_address, b->tailnet_address) == 0 && a->mismatch == b->mismatch &&
           a->removed == b->removed && a->friend_ == b->friend_ && a->tv == b->tv;
}

/* Unlocks, then reports the list if it is not the one reported last. */
static void unlock_and_tell(tr_nearby_t *n, const names_t *names) {
    use_names_locked(n, names);
    tr_nearby_device_t now[TR_NEARBY_DEVICES_MAX];
    size_t count = copy_devices_locked(n, names, now, TR_NEARBY_DEVICES_MAX);
    bool news = count != n->told_count;
    for (size_t i = 0; i < count && !news; ++i) news = !same_device(&now[i], &n->told[i]);
    memcpy(n->told, now, count * sizeof(now[0]));
    n->told_count = count;
    pthread_mutex_unlock(&n->mu);
    if (news) tr_nearby_auto_wake(n);
    if (news && n->on_devices) n->on_devices(n->user);
}

void tr_nearby_devices_changed(tr_nearby_t *n) {
    tr_nearby_friends_prune(n); /* pairing or removing a device ends its friendship */
    names_t names;
    read_names(n, &names);
    pthread_mutex_lock(&n->mu);
    unlock_and_tell(n, &names);
}

/* The device was announced at this address. What it said of itself over Tailscale, where its
 * key was checked, stays. */
static void set_lan_locked(tr_nearby_seen_t *d, const tr_mdns_found_t *f, int64_t now) {
    tr_mdns_found_t known = d->found;
    d->found = *f;
    if (d->routes[TR_NEARBY_TAILNET].port) {
        memcpy(d->found.name, known.name, sizeof(known.name));
        memcpy(d->found.type, known.type, sizeof(known.type));
        memcpy(d->found.user, known.user, sizeof(known.user));
    }
    tr_nearby_route_t *r = &d->routes[TR_NEARBY_LAN];
    *r = (tr_nearby_route_t){.port = f->port, .seen_ms = now};
    memcpy(r->ip, f->ip, sizeof(r->ip));
}

/* Only the address a device is listed at may change its entry. Anybody could say
 * goodbye in its name, or claim that it moved: that counts once a check finds the old
 * address silent. */
static void believe_locked(tr_nearby_t *n, size_t i, const tr_mdns_found_t *f) {
    tr_nearby_seen_t *d = &n->devices[i];
    const tr_nearby_route_t *lan = &d->routes[TR_NEARBY_LAN];
    if (!lan->port) {
        if (!f->gone) set_lan_locked(d, f, tr_nearby_now_ms());
    } else if (!is_at(lan, f->ip)) {
        d->claim = *f;
        d->claimed = true;
    } else if (f->gone) {
        (void)drop_route_locked(n, i, TR_NEARBY_LAN);
    } else {
        set_lan_locked(d, f, tr_nearby_now_ms());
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
    names_t names;
    read_names(n, &names);
    tr_mdns_found_t clean = *f; /* an invalid username counts as none */
    (void)tr_nearby_user_clean(f->user, clean.user);
    f = &clean;

    pthread_mutex_lock(&n->mu);
    size_t i = device_index_locked(n, f->id);
    bool listed = i < n->device_count;
    bool welcome = usable && (!loopback || n->on_loopback) && i < TR_NEARBY_DEVICES_MAX &&
                   others_at_locked(n, i, f->ip) < DEVICES_PER_ADDRESS;
    if (listed && (f->gone || welcome)) {
        believe_locked(n, i, f);
    } else if (welcome) {
        tr_nearby_seen_t *d = &n->devices[n->device_count++];
        *d = (tr_nearby_seen_t){0};
        set_lan_locked(d, f, tr_nearby_now_ms());
    }
    unlock_and_tell(n, &names);
}

/* ---- Tailscale ---- */

/* The device was heard at `r`. False when its present route works, as far as we know: then that
 * one is asked soon, and stays if it answers. */
static bool may_move_locked(tr_nearby_t *n, tr_nearby_seen_t *d, const tr_nearby_route_t *r) {
    tr_nearby_route_t *known = &d->routes[TR_NEARBY_TAILNET];
    if (!known->port || known->misses > 0 || (is_at(known, r->ip) && known->port == r->port)) return true;
    if (!known->doubted) (void)eventfd_write(n->tailnet_wake_fd, 1);
    known->doubted = true;
    return false;
}

/* The key was checked, so what the device says of itself counts. */
void tr_nearby_heard(tr_nearby_t *n, const char *id, const tr_nearby_hello_t *hello, uint32_t addr,
                     uint16_t port, uint32_t local, bool answered) {
    tr_nearby_route_t r = {.port = port};
    struct in_addr in = {.s_addr = addr};
    if (port == 0 || !inet_ntop(AF_INET, &in, r.ip, sizeof(r.ip)) || strcmp(id, n->identity.id) == 0) return;

    names_t names;
    read_names(n, &names);
    pthread_mutex_lock(&n->mu);
    r.seen_ms = r.asked_ms = tr_nearby_tailnet_ms(n);
    /* Tailscale may have ended, or given us another address, since the connection began. */
    bool current = tr_nearby_is_tailnet(addr, local, n->own_tailnet_ip);
    /* Whoever answers there has taken the place of anybody else. */
    for (size_t i = n->device_count; current && answered && i-- > 0;) {
        const tr_nearby_route_t *other = &n->devices[i].routes[TR_NEARBY_TAILNET];
        if (is_at(other, r.ip) && other->port == port && strcmp(n->devices[i].found.id, id) != 0) {
            (void)drop_route_locked(n, i, TR_NEARBY_TAILNET);
        }
    }
    size_t i = device_index_locked(n, id);
    if (current && i < TR_NEARBY_DEVICES_MAX &&
        others_at_locked(n, i, r.ip) < DEVICES_PER_ADDRESS) {
        tr_nearby_seen_t *d = &n->devices[i];
        if (i == n->device_count) {
            n->device_count++;
            *d = (tr_nearby_seen_t){0};
            snprintf(d->found.id, sizeof(d->found.id), "%s", id);
        }
        if (may_move_locked(n, d, &r)) {
            snprintf(d->found.name, sizeof(d->found.name), "%s", hello->name);
            snprintf(d->found.type, sizeof(d->found.type), "%s", hello->device);
            memcpy(d->found.user, hello->user, sizeof(d->found.user));
            d->routes[TR_NEARBY_TAILNET] = r;
        }
    }
    unlock_and_tell(n, &names);
}

void tr_nearby_ble_heard(tr_nearby_t *n, const char *id, const tr_nearby_hello_t *hello,
                         const tr_nearby_bt_addr_t *bt) {
    if (!id || !hello || !bt || bt->psm == 0 || strcmp(id, n->identity.id) == 0) return;
    names_t names;
    read_names(n, &names);
    pthread_mutex_lock(&n->mu);
    size_t i = device_index_locked(n, id);
    if (i < TR_NEARBY_DEVICES_MAX) {
        tr_nearby_seen_t *d = &n->devices[i];
        if (i == n->device_count) {
            n->device_count++;
            *d = (tr_nearby_seen_t){0};
            snprintf(d->found.id, sizeof(d->found.id), "%s", id);
        }
        if (!d->routes[TR_NEARBY_LAN].port && !d->routes[TR_NEARBY_TAILNET].port) {
            snprintf(d->found.name, sizeof(d->found.name), "%s", hello->name);
            snprintf(d->found.type, sizeof(d->found.type), "%s", hello->device);
            memcpy(d->found.user, hello->user, sizeof(d->found.user));
        }
        d->routes[TR_NEARBY_BLUETOOTH] = (tr_nearby_route_t){.bt = *bt, .seen_ms = tr_nearby_now_ms()};
    }
    unlock_and_tell(n, &names);
}

void tr_nearby_missed(tr_nearby_t *n, uint32_t addr, uint16_t port, int64_t asked_ms) {
    char ip[INET_ADDRSTRLEN] = "";
    struct in_addr in = {.s_addr = addr};
    (void)inet_ntop(AF_INET, &in, ip, sizeof(ip));
    names_t names;
    read_names(n, &names);
    pthread_mutex_lock(&n->mu);
    for (size_t i = n->device_count; i-- > 0;) {
        tr_nearby_route_t *r = &n->devices[i].routes[TR_NEARBY_TAILNET];
        /* It may have introduced itself meanwhile. */
        if (!is_at(r, ip) || r->port != port || r->seen_ms > asked_ms) continue;
        if (++r->misses >= MISSES_MAX) (void)drop_route_locked(n, i, TR_NEARBY_TAILNET);
    }
    unlock_and_tell(n, &names);
}

bool tr_nearby_set_own_tailnet(tr_nearby_t *n, uint32_t own) {
    names_t names;
    read_names(n, &names);
    pthread_mutex_lock(&n->mu);
    bool changed = n->own_tailnet_ip != own;
    n->own_tailnet_ip = own;
    for (size_t i = n->device_count; changed && i-- > 0;) {
        (void)drop_route_locked(n, i, TR_NEARBY_TAILNET);
    }
    unlock_and_tell(n, &names);
    return changed;
}

/* ---- silent devices ---- */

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
        found = d->routes[TR_NEARBY_LAN].port != 0 &&
                (d->routes[TR_NEARBY_LAN].seen_ms <= now - DEVICE_TTL_MS ||
                 (d->claimed && now - d->checked_ms >= DISCOVERY_TICK_MS));
        if (found) dev = *d;
    }
    pthread_mutex_unlock(&n->mu);
    if (!found) return false;

    const tr_nearby_route_t *tried = &dev.routes[TR_NEARBY_LAN];
    int64_t deadline = tr_nearby_now_ms() + PROBE_MS;
    tr_nearby_tls_t t = {.fd = -1, .stop_fd = {n->stop_fd, -1}};
    bool answers = tr_nearby_tcp_connect(&t, tried->ip, tried->port, deadline) == TR_NEARBY_IO_OK;
    tr_nearby_tls_close(&t, false);

    names_t names;
    read_names(n, &names);
    pthread_mutex_lock(&n->mu);
    size_t i = device_index_locked(n, dev.found.id);
    if (i < n->device_count && n->devices[i].routes[TR_NEARBY_LAN].port != 0) {
        tr_nearby_seen_t *d = &n->devices[i];
        tr_nearby_route_t *lan = &d->routes[TR_NEARBY_LAN];
        bool heard = lan->seen_ms != tried->seen_ms; /* meanwhile, from its own address */
        bool moved = d->claimed && !d->claim.gone &&
                     others_at_locked(n, i, d->claim.ip) < DEVICES_PER_ADDRESS;
        d->checked_ms = tr_nearby_now_ms();
        if (answers || heard) {
            d->claimed = false;
            if (answers) lan->seen_ms = d->checked_ms;
        } else if (moved) {
            d->claimed = false;
            set_lan_locked(d, &d->claim, d->checked_ms);
        } else {
            (void)drop_route_locked(n, i, TR_NEARBY_LAN);
        }
    }
    unlock_and_tell(n, &names);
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
    for (size_t i = 0; i < n->device_count; ++i) n->devices[i].routes[TR_NEARBY_LAN].seen_ms -= DEVICE_TTL_MS;
    pthread_mutex_unlock(&n->mu);
    while (check_one_silent_device(n)) {
    }
}
#endif

/* ---- discovery ---- */

/* Follows visibility, who may ask, and address changes, and drops devices that went away. */
void *tr_nearby_discovery_main(void *arg) {
    tr_nearby_t *n = arg;
    char ip[INET_ADDRSTRLEN] = "";
    uint16_t own_port = 0; /* of `own` */
    bool own_anonymous = false;
    char own_user[64] = "";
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
        bool anonymous = n->trust && tr_nearby_trust_who(n->trust) == TR_NEARBY_WHO_PAIRED;
        char user[64] = ""; /* named only when everybody may see us */
        if (n->trust && tr_nearby_trust_who(n->trust) == TR_NEARBY_WHO_EVERYONE) tr_nearby_own_user(n, user);
        if (own && (port != own_port || anonymous != own_anonymous || strcmp(user, own_user) != 0)) {
            tr_mdns_stop(own);
            own = NULL;
        }
        if (ip[0] && port != 0 && !own) {
            own = tr_nearby_announce(n, SERVICE, ip, port, anonymous, user);
            memcpy(own_user, user, sizeof(own_user));
            own_port = port;
            own_anonymous = anonymous;
        }
        bool more = check_one_silent_device(n);
        tr_nearby_mesh_tick_lan(n);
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
