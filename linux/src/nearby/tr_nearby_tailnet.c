#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>

#include <openssl/rand.h>

/* Tailscale carries no announcements, so each computer and phone there is asked who it is. */

#define LOOK_MS 30000
#define READ_MS 30000
#define READ_LOOKING_MS 10000
#define READ_DOUBTED_MS 5000 /* Tailscale may have started since */
/* Between two hellos to the same device */
#define ASK_LOOKING_MS 10000
#define ASK_DESKTOP_MS 60000
#define ASK_PHONE_MS (5 * 60000) /* each one wakes it up */
#define ASK_LIMIT_MS 5000
#define NEVER (INT64_MIN / 2)

#ifdef TR_NEARBY_TEST_HOOKS
static uint16_t g_ask_port = TR_NEARBY_DEFAULT_PORT;

void tr_nearby_test_ask_port(uint16_t port) { g_ask_port = port; }

void tr_nearby_test_advance(tr_nearby_t *n, int64_t ms) {
    pthread_mutex_lock(&n->mu);
    n->clock_ahead_ms += ms;
    pthread_mutex_unlock(&n->mu);
    (void)eventfd_write(n->tailnet_wake_fd, 1);
    tr_nearby_auto_wake(n);
}
#else
static const uint16_t g_ask_port = TR_NEARBY_DEFAULT_PORT;
#endif

int64_t tr_nearby_tailnet_ms(const tr_nearby_t *n) { return tr_nearby_now_ms() + n->clock_ahead_ms; }

static bool looking_locked(const tr_nearby_t *n) {
    return n->looked_ms != 0 && tr_nearby_tailnet_ms(n) - n->looked_ms < LOOK_MS;
}

void tr_nearby_looking(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    bool news = !looking_locked(n);
    n->looked_ms = tr_nearby_tailnet_ms(n);
    pthread_mutex_unlock(&n->mu);
    if (news) (void)eventfd_write(n->tailnet_wake_fd, 1);
    tr_nearby_ble_wake(n);
}

bool tr_nearby_through_tailnet(tr_nearby_t *n, int fd, uint32_t peer, uint32_t *local) {
    struct sockaddr_in here = {0};
    socklen_t len = sizeof(here);
    if (getsockname(fd, (struct sockaddr *)&here, &len) != 0) return false;
    *local = here.sin_addr.s_addr;
    pthread_mutex_lock(&n->mu);
    bool ok = tr_nearby_is_tailnet(peer, *local, n->own_tailnet_ip);
    pthread_mutex_unlock(&n->mu);
    return ok;
}

/* When our address does not fit, Tailscale may have started since: the search looks soon, but
 * nothing waits here for that. */
bool tr_nearby_arrived_tailnet(tr_nearby_t *n, uint32_t peer, int fd) {
    struct sockaddr_in local = {0};
    socklen_t len = sizeof(local);
    if (!n->tailnet || getsockname(fd, (struct sockaddr *)&local, &len) != 0) return false;
    uint32_t here = local.sin_addr.s_addr;
    pthread_mutex_lock(&n->mu);
    uint32_t own = n->own_tailnet_ip;
    bool news = own != here && tr_nearby_in_tailnet_range(here) && !n->own_tailnet_doubted;
    if (news) n->own_tailnet_doubted = true;
    pthread_mutex_unlock(&n->mu);
    if (news) (void)eventfd_write(n->tailnet_wake_fd, 1);
    return tr_nearby_is_tailnet(peer, here, own) && tr_nearby_arrived_where(fd, own);
}

/* ---- one hello ---- */

/* A key for one question, so that whoever is asked cannot tell which device asks. Its
 * certificate looks like every other one. */
SSL_CTX *tr_nearby_throwaway_context(const tr_nearby_identity_t *own) {
    uint64_t serial = 0;
    tr_nearby_identity_t once = {.key = EVP_EC_gen("P-256"), .cert = X509_dup(own->cert)};
    bool ok = once.key && once.cert && RAND_bytes((unsigned char *)&serial, sizeof(serial)) == 1 &&
              ASN1_INTEGER_set_uint64(X509_get_serialNumber(once.cert), serial) == 1 &&
              X509_time_adj_ex(X509_getm_notBefore(once.cert), -1, 0, NULL) &&
              X509_time_adj_ex(X509_getm_notAfter(once.cert), 1, 0, NULL) &&
              X509_set_pubkey(once.cert, once.key) == 1 &&
              X509_sign(once.cert, once.key, EVP_sha256()) > 0;
    SSL_CTX *ctx = ok ? tr_nearby_tls_context(&once) : NULL; /* has its own references */
    tr_nearby_identity_free(&once);
    return ctx;
}

/* 0 while hidden */
uint16_t tr_nearby_open_port(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    uint16_t port = n->visible ? n->port : 0;
    pthread_mutex_unlock(&n->mu);
    return port;
}

/* Connects with the key in `ctx`; `id` receives whose key answered. Without Tailscale's own
 * interface the connection could end up anywhere, so nothing is said before that is checked. */
static bool meet(tr_nearby_t *n, tr_nearby_tls_t *t, SSL_CTX *ctx, const tr_nearby_ask_t *ask, int64_t deadline,
                 char id[TR_NEARBY_ID_LEN + 1], uint32_t *local) {
    char ip[INET_ADDRSTRLEN];
    struct in_addr in = {.s_addr = ask->addr};
    return inet_ntop(AF_INET, &in, ip, sizeof(ip)) &&
           tr_nearby_tcp_connect(t, ip, ask->port, deadline) == TR_NEARBY_IO_OK &&
           tr_nearby_through_tailnet(n, t->fd, ask->addr, local) &&
           tr_nearby_tls_handshake(t, ctx, false, deadline) == TR_NEARBY_IO_OK &&
           tr_nearby_tls_peer_id(t, id);
}

/* True when a device of ours answered, whoever it is. Whoever may not know us is asked with
 * another key and never told who asks. When only paired devices may, that key also finds out
 * who is there first. */
static bool say_hello(tr_nearby_t *n, tr_nearby_tls_t *t, const tr_nearby_ask_t *ask) {
    char id[TR_NEARBY_ID_LEN + 1];
    uint32_t local;
    int64_t deadline = tr_nearby_now_ms() + ASK_LIMIT_MS;
    uint16_t own_port = tr_nearby_open_port(n);
    bool open = own_port && (!n->trust || tr_nearby_trust_who(n->trust) == TR_NEARBY_WHO_EVERYONE);
    if (!open) {
        SSL_CTX *once = tr_nearby_throwaway_context(&n->identity);
        bool met = once && meet(n, t, once, ask, deadline, id, &local);
        SSL_CTX_free(once); /* the connection has its own reference */
        if (!met) return false;
        open = own_port && tr_nearby_trusts(n, id) && tr_nearby_welcomes(n, id);
        if (open) tr_nearby_tls_close(t, false);
    }
    if (open && !meet(n, t, n->ctx, ask, deadline, id, &local)) return false;

    tr_nearby_hello_t own = {.device = "desktop"}, peer;
    memcpy(own.name, n->name, sizeof(own.name));
    if (open) tr_nearby_own_user(n, own.user);
    /* It may be somebody else now, or we may be hidden meanwhile. */
    own.port = open && tr_nearby_open_port(n) == own_port && tr_nearby_welcomes(n, id) ? own_port : 0;
    if (own.port != 0) tr_nearby_mesh_fill_hello(n, id, &own);
    int64_t left = deadline - tr_nearby_now_ms();
    if (left <= 0 || tr_nearby_frame_write(t, tr_nearby_hello_build(&own, false), (int)left) != TR_NEARBY_IO_OK) {
        return false;
    }
    char *json = NULL;
    size_t len = 0;
    bool ok = tr_nearby_frame_read(t, &json, &len, deadline) == TR_NEARBY_IO_OK &&
              tr_nearby_hello_parse(json, len, true, &peer);
    free(json);
    if (ok) {
        tr_nearby_heard(n, id, &peer, ask->addr, ask->port, local, true);
        tr_nearby_mesh_ingest(n, ask->addr, ask->port, &peer);
    }
    return ok;
}

static void *ask_one(void *arg) {
    tr_nearby_ask_t *ask = arg;
    tr_nearby_t *n = ask->owner;
    tr_nearby_tls_t t = {.fd = -1, .stop_fd = {n->stop_fd, -1}};
    bool answered = say_hello(n, &t, ask);
    tr_nearby_tls_close(&t, false);
    if (!answered) {
        tr_nearby_missed(n, ask->addr, ask->port, ask->asked_ms);
        pthread_mutex_lock(&n->mu);
        tr_nearby_mesh_miss_locked(n, ask->addr, ask->port, ask->asked_ms);
        pthread_mutex_unlock(&n->mu);
    }
    pthread_mutex_lock(&n->mu);
    ask->used = false;
    pthread_mutex_unlock(&n->mu);
    (void)eventfd_write(n->tailnet_wake_fd, 1);
    tr_nearby_worker_done(n);
    return NULL;
}

/* ---- whom to ask, and when ---- */

/* Only the search thread uses this. */
typedef struct {
    tr_nearby_tailnet_t net;
    int64_t asked_ms[TR_NEARBY_TAILNET_PEERS_MAX]; /* of each peer */
    int64_t read_ms;
} search_t;

typedef struct {
    uint32_t addr;
    uint16_t port; /* 0: nobody */
    int64_t due_ms;
} target_t;

static void read_tailnet(tr_nearby_t *n, search_t *s) {
    tr_nearby_tailnet_t net = {0};
    if (!n->tailnet(n->user, &net, &n->quit) || !tr_nearby_in_tailnet_range(net.own)) net = (tr_nearby_tailnet_t){0};
    if (net.count > TR_NEARBY_TAILNET_PEERS_MAX) net.count = TR_NEARBY_TAILNET_PEERS_MAX;
    bool changed = tr_nearby_set_own_tailnet(n, net.own);
    int64_t asked[TR_NEARBY_TAILNET_PEERS_MAX];
    for (size_t i = 0; i < net.count; ++i) {
        asked[i] = NEVER;
        for (size_t k = 0; k < s->net.count && !changed; ++k) {
            if (s->net.peers[k].addr == net.peers[i].addr) asked[i] = s->asked_ms[k];
        }
    }
    s->net = net;
    memcpy(s->asked_ms, asked, net.count * sizeof(asked[0]));
}

static bool being_asked_locked(const tr_nearby_t *n, uint32_t addr, uint16_t port) {
    for (size_t i = 0; i < TR_NEARBY_ASKS_MAX; ++i) {
        if (n->asks[i].used && n->asks[i].addr == addr && n->asks[i].port == port) return true;
    }
    return false;
}

static void consider(target_t *best, uint32_t addr, uint16_t port, int64_t last_ms, bool is_phone, bool looking) {
    int64_t due = last_ms + (looking ? ASK_LOOKING_MS : is_phone ? ASK_PHONE_MS : ASK_DESKTOP_MS);
    if (best->port == 0 || due < best->due_ms) *best = (target_t){addr, port, due};
}

/* The one whose turn comes first: listed devices where they are, and every peer at the usual
 * port, also when somebody else there claims to be at another one. */
static target_t next_target_locked(const tr_nearby_t *n, const search_t *s, bool looking) {
    target_t best = {0};
    bool listed[TR_NEARBY_TAILNET_PEERS_MAX] = {false};
    for (size_t i = 0; i < n->device_count; ++i) {
        const tr_nearby_route_t *r = &n->devices[i].routes[TR_NEARBY_TAILNET];
        struct in_addr in;
        if (r->port == 0 || inet_pton(AF_INET, r->ip, &in) != 1) continue;
        for (size_t k = 0; k < s->net.count; ++k) {
            listed[k] = listed[k] || (s->net.peers[k].addr == in.s_addr && r->port == g_ask_port);
        }
        if (being_asked_locked(n, in.s_addr, r->port)) continue;
        bool sleeps = strcmp(n->devices[i].found.type, "phone") == 0 && !r->doubted;
        consider(&best, in.s_addr, r->port, r->asked_ms, sleeps, looking);
    }
    for (size_t k = 0; k < s->net.count; ++k) {
        uint32_t addr = s->net.peers[k].addr;
        if (listed[k] || addr == s->net.own || !tr_nearby_in_tailnet_range(addr) || being_asked_locked(n, addr, g_ask_port)) {
            continue;
        }
        consider(&best, addr, g_ask_port, s->asked_ms[k], s->net.peers[k].is_phone, looking);
    }
    uint32_t h_addr = 0;
    uint16_t h_port = 0;
    int64_t h_due = 0;
    int64_t now = tr_nearby_tailnet_ms(n);
    if (tr_nearby_mesh_next_tailnet_locked(n, now, looking ? ASK_LOOKING_MS : ASK_DESKTOP_MS, &h_addr, &h_port, &h_due)) {
        if (best.port == 0 || h_due < best.due_ms) best = (target_t){h_addr, h_port, h_due};
    }
    return best;
}

/* Notes the time for the peer and for every device listed exactly there. */
static void note_asked_locked(tr_nearby_t *n, search_t *s, const target_t *to, int64_t now) {
    tr_nearby_mesh_note_tailnet_locked(n, to->addr, to->port, now);
    for (size_t k = 0; k < s->net.count; ++k) {
        if (s->net.peers[k].addr == to->addr && to->port == g_ask_port) s->asked_ms[k] = now;
    }
    for (size_t i = 0; i < n->device_count; ++i) {
        tr_nearby_route_t *r = &n->devices[i].routes[TR_NEARBY_TAILNET];
        struct in_addr in;
        if (r->port == to->port && inet_pton(AF_INET, r->ip, &in) == 1 && in.s_addr == to->addr) {
            r->asked_ms = now;
            r->doubted = false;
        }
    }
}

/* How long until the network is read again; 0 or less when that is due. */
static int64_t read_in_locked(const tr_nearby_t *n, const search_t *s) {
    int64_t pause = n->own_tailnet_doubted ? READ_DOUBTED_MS : looking_locked(n) ? READ_LOOKING_MS : READ_MS;
    return s->read_ms + pause - tr_nearby_tailnet_ms(n);
}

/* Sends every hello that is due, as far as there is room. Returns how long the thread may
 * sleep unless woken. */
static int64_t ask_due(tr_nearby_t *n, search_t *s) {
    for (;;) {
        pthread_mutex_lock(&n->mu);
        int64_t now = tr_nearby_tailnet_ms(n);
        bool looking = looking_locked(n);
        int64_t read_in = read_in_locked(n, s);
        tr_nearby_ask_t *ask = NULL;
        for (size_t i = 0; i < TR_NEARBY_ASKS_MAX && !ask; ++i) {
            if (!n->asks[i].used) ask = &n->asks[i];
        }
        target_t to = {0};
        /* Without room, the end of a hello wakes the thread. */
        if (ask && s->net.own != 0) to = next_target_locked(n, s, looking);
        bool due = to.port != 0 && to.due_ms <= now;
        if (due) {
            *ask = (tr_nearby_ask_t){.owner = n, .used = true, .addr = to.addr, .port = to.port, .asked_ms = now};
            note_asked_locked(n, s, &to, now);
        }
        pthread_mutex_unlock(&n->mu);
        if (!due) {
            int64_t ask_in = to.port != 0 ? to.due_ms - now : read_in;
            int64_t sleep = ask_in < read_in ? ask_in : read_in;
            return sleep > 0 ? sleep : 0;
        }
        if (!tr_nearby_spawn(n, ask_one, ask)) { /* its turn comes again */
            pthread_mutex_lock(&n->mu);
            ask->used = false;
            pthread_mutex_unlock(&n->mu);
        }
    }
}

static bool read_due(tr_nearby_t *n, const search_t *s) {
    pthread_mutex_lock(&n->mu);
    bool due = read_in_locked(n, s) <= 0;
    if (due) n->own_tailnet_doubted = false;
    pthread_mutex_unlock(&n->mu);
    return due;
}

void *tr_nearby_tailnet_main(void *arg) {
    tr_nearby_t *n = arg;
    search_t s = {.read_ms = NEVER};
    for (;;) {
        if (read_due(n, &s)) {
            pthread_mutex_lock(&n->mu);
            int64_t ahead = n->clock_ahead_ms;
            pthread_mutex_unlock(&n->mu);
            read_tailnet(n, &s);
            pthread_mutex_lock(&n->mu);
            /* A test may move the clock while the network is read; that time counts. */
            s.read_ms = tr_nearby_tailnet_ms(n) - (n->clock_ahead_ms - ahead);
            pthread_mutex_unlock(&n->mu);
        }
        int64_t sleep = ask_due(n, &s);
        struct pollfd p[2] = {{.fd = n->stop_fd, .events = POLLIN}, {.fd = n->tailnet_wake_fd, .events = POLLIN}};
        (void)poll(p, 2, (int)sleep);
        if (p[0].revents) break;
        if (p[1].revents) {
            eventfd_t drained;
            (void)eventfd_read(n->tailnet_wake_fd, &drained);
        }
    }
    tr_nearby_worker_done(n);
    return NULL;
}
