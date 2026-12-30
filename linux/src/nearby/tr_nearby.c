#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include "mdns/tr_mdns.h"
#include "tr_reach.h"

#include <arpa/inet.h>
#include <limits.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <unistd.h>

_Static_assert(sizeof(((tr_nearby_device_t *)0)->id) == TR_NEARBY_ID_LEN + 1 &&
                   sizeof(((tr_nearby_transfer_t *)0)->peer_id) == TR_NEARBY_ID_LEN + 1 &&
                   sizeof(((tr_mdns_found_t *)0)->id) == TR_NEARBY_ID_LEN + 1,
               "room for a device id");
_Static_assert(sizeof(((tr_nearby_paired_t *)0)->name) == sizeof(((tr_nearby_transfer_t *)0)->peer_name),
               "room for a stored name");

static void ring(int fd) {
    uint64_t one = 1;
    ssize_t ignored = write(fd, &one, sizeof(one));
    (void)ignored;
}

/* ---- threads ---- */

bool tr_nearby_spawn(tr_nearby_t *n, void *(*fn)(void *), void *arg) {
    pthread_mutex_lock(&n->mu);
    bool ok = !n->stopping;
    if (ok) n->workers++;
    pthread_mutex_unlock(&n->mu);
    if (!ok) return false;

    /* The host's signals belong to its main thread. Blocking SIGPIPE also makes
     * writing to a closed connection an ordinary error. */
    sigset_t block, old;
    sigfillset(&block);
    static const int own[] = {SIGSEGV, SIGBUS, SIGFPE, SIGILL, SIGABRT};
    for (size_t i = 0; i < sizeof(own) / sizeof(own[0]); ++i) sigdelset(&block, own[i]);
    pthread_sigmask(SIG_SETMASK, &block, &old);
    pthread_t thread;
    ok = pthread_create(&thread, NULL, fn, arg) == 0;
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    if (ok) {
        pthread_detach(thread);
    } else {
        tr_nearby_worker_done(n);
    }
    return ok;
}

void tr_nearby_worker_done(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    if (--n->workers == 0) pthread_cond_broadcast(&n->idle);
    pthread_mutex_unlock(&n->mu);
}

/* ---- life cycle ---- */

void tr_nearby_set_visible(tr_nearby_t *n, bool visible) {
    pthread_mutex_lock(&n->mu);
    n->visible = visible;
    pthread_mutex_unlock(&n->mu);
    ring(n->listen_wake_fd);
    ring(n->wake_fd);
    tr_nearby_ble_wake(n);
}

void tr_nearby_scan_now(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    n->search->now = true;
    pthread_mutex_unlock(&n->mu);
    ring(n->wake_fd);
    tr_nearby_looking(n);
}

bool tr_nearby_visible(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    bool visible = n->visible;
    pthread_mutex_unlock(&n->mu);
    return visible;
}

bool tr_nearby_set_who(tr_nearby_t *n, tr_nearby_who_t who) {
    if (!n->trust || !tr_nearby_trust_set_who(n->trust, who)) return false;
    do { /* somebody else may choose at the same time */
        who = tr_nearby_trust_who(n->trust);
        tr_nearby_set_visible(n, who != TR_NEARBY_WHO_NOBODY);
    } while (tr_nearby_trust_who(n->trust) != who);
    /* A pairing that takes its place after this sees the choice itself. */
    tr_nearby_pairing_t now = {0};
    pthread_mutex_lock(&n->mu);
    if (n->pair) now = n->pair->pub;
    pthread_mutex_unlock(&n->mu);
    if (now.incoming && (!tr_nearby_welcomes(n, now.peer_id) || /* friends may not pair */
                         (who == TR_NEARBY_WHO_PAIRED && !tr_nearby_trusts(n, now.peer_id)))) {
        (void)tr_nearby_pair_cancel(n, now.id);
    }
    return true;
}

bool tr_nearby_trusts(tr_nearby_t *n, const char *peer_id) {
    return n->trust && tr_nearby_trust_find(n->trust, peer_id, NULL);
}

/* The device whose chat channel this thread serves by the welcome hook alone. */
static _Thread_local struct { const tr_nearby_t *n; char id[TR_NEARBY_ID_LEN + 1]; } t_chat;

static bool hooked(tr_nearby_t *n, const char *peer_id) {
    pthread_mutex_lock(&n->mu);
    bool (*fn)(void *, const char *) = n->welcome_hook;
    void *user = n->welcome_user;
    pthread_mutex_unlock(&n->mu);
    return fn && fn(user, peer_id);
}

bool tr_nearby_welcomes(tr_nearby_t *n, const char *peer_id) {
    if (!tr_nearby_visible(n)) return false;
    tr_nearby_who_t who = n->trust ? tr_nearby_trust_who(n->trust) : TR_NEARBY_WHO_EVERYONE;
    if (who == TR_NEARBY_WHO_EVERYONE) return true;
    if (who != TR_NEARBY_WHO_PAIRED) return false;
    if (tr_nearby_trusts(n, peer_id) || tr_nearby_is_friend(n, peer_id)) return true;
    return t_chat.n == n && strcmp(t_chat.id, peer_id) == 0 && hooked(n, peer_id);
}

void tr_nearby_chat_forget(void) { t_chat.n = NULL; }

bool tr_nearby_chat_admit(tr_nearby_t *n, const char *peer_id) {
    if (!tr_nearby_visible(n) || !n->trust || tr_nearby_trust_who(n->trust) != TR_NEARBY_WHO_PAIRED ||
        !hooked(n, peer_id)) {
        return false;
    }
    t_chat.n = n;
    snprintf(t_chat.id, sizeof(t_chat.id), "%s", peer_id);
    return true;
}

void tr_nearby_set_person(tr_nearby_t *n, struct tr_person *p) {
    pthread_mutex_lock(&n->mu);
    n->person = p;
    pthread_mutex_unlock(&n->mu);
}

struct tr_person *tr_nearby_person_of(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    struct tr_person *p = n->person;
    pthread_mutex_unlock(&n->mu);
    return p;
}

void tr_nearby_set_welcome_hook(tr_nearby_t *n, bool (*fn)(void *user, const char *device_id), void *user) {
    pthread_mutex_lock(&n->mu);
    n->welcome_hook = fn;
    n->welcome_user = user;
    pthread_mutex_unlock(&n->mu);
}

const char *tr_nearby_id(const tr_nearby_t *n) { return n->identity.id; }
const char *tr_nearby_name(const tr_nearby_t *n) { return n->name; }

uint16_t tr_nearby_port(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    uint16_t port = n->port;
    pthread_mutex_unlock(&n->mu);
    return port;
}

static void destroy(tr_nearby_t *n) {
    tr_nearby_outbox_close(n->outbox);
    tr_nearby_parts_close(n->parts);
    tr_nearby_ble_destroy(n);
    tr_nearby_friends_close(n->friends);
    if (n->listen_fd >= 0) close(n->listen_fd);
    if (n->stop_fd >= 0) close(n->stop_fd);
    if (n->wake_fd >= 0) close(n->wake_fd);
    if (n->listen_wake_fd >= 0) close(n->listen_wake_fd);
    if (n->tailnet_wake_fd >= 0) close(n->tailnet_wake_fd);
    if (n->auto_wake_fd >= 0) close(n->auto_wake_fd);
    SSL_CTX_free(n->ctx);
    tr_nearby_identity_free(&n->identity);
    tr_reach_free(n);
    free(n->search);
    pthread_cond_destroy(&n->idle);
    pthread_mutex_destroy(&n->mu);
    free(n);
}

/* The store is in `dir`, or else beside the key, which is in the settings folder. */
static void open_friends(tr_nearby_t *n, const char *dir, const char *identity_path) {
    char beside[PATH_MAX] = ".";
    const char *slash = identity_path ? strrchr(identity_path, '/') : NULL;
    if (slash) snprintf(beside, sizeof(beside), "%.*s", (int)(slash - identity_path), identity_path);
    n->friends = tr_nearby_friends_open(dir ? dir : beside);
    char file[PATH_MAX + 32];
    snprintf(file, sizeof(file), "%s/nearby-outbox.json", beside);
    n->outbox = tr_nearby_outbox_open(file);
    snprintf(file, sizeof(file), "%s/nearby-parts.json", beside);
    n->parts = tr_nearby_parts_open(file);
    tr_nearby_friends_prune(n);
}

tr_nearby_t *tr_nearby_start(const tr_nearby_config_t *cfg) {
    if (cfg && cfg->err && cfg->err_cap) cfg->err[0] = '\0';
    tr_nearby_t *n = (cfg && cfg->transfer) ? calloc(1, sizeof(*n)) : NULL;
    if (!n || !(n->search = calloc(1, sizeof(*n->search)))) {
        free(n);
        return NULL;
    }
    pthread_mutex_init(&n->mu, NULL);
    pthread_cond_init(&n->idle, NULL);
    n->listen_fd = -1;
    n->wanted_port = cfg->port;
    n->transfer = cfg->transfer;
    n->answer_timeout_ms = cfg->answer_timeout_ms > 0 ? cfg->answer_timeout_ms : 60000;
    n->idle_ms = TR_NEARBY_IDLE_MS, n->offer_ms = TR_NEARBY_OFFER_MS;
    n->on_change = cfg->on_change;
    n->on_devices = cfg->on_devices;
    n->tailnet = cfg->tailnet;
    n->user = cfg->user;
    n->trust = cfg->trust;
    n->on_pairing = cfg->on_pairing;
    n->on_passkey_pause = cfg->on_passkey_pause;
    n->on_unpaired = cfg->on_unpaired;
    n->grant = cfg->grant;
    n->on_access = cfg->on_access;
    n->on_prompts = cfg->on_prompts;
    n->visible = !cfg->hidden && !(n->trust && tr_nearby_trust_who(n->trust) == TR_NEARBY_WHO_NOBODY);
    tr_nearby_set_name(n, cfg->display_name);
    open_friends(n, cfg->friends_dir, cfg->identity_path);
    (void)tr_nearby_friend_service_add(n); /* the first one, so there is room */
    bool reach = tr_reach_add(n);
    n->stop_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    n->wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    n->listen_wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    n->tailnet_wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    n->auto_wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);

    const char *why = NULL;
    if (n->stop_fd < 0 || n->wake_fd < 0 || n->listen_wake_fd < 0 || n->tailnet_wake_fd < 0 ||
        n->auto_wake_fd < 0) {
        why = "out of file descriptors";
    } else if (!tr_nearby_identity_load(cfg->identity_path, &n->identity)) {
        why = "the device key cannot be read or created";
    } else if (!(n->ctx = tr_nearby_tls_context(&n->identity))) {
        why = "TLS cannot be set up";
    } else if (n->visible && !tr_nearby_listen(n)) {
        why = "no port can be opened";
    } else if (!n->outbox || !n->parts) {
        why = "out of memory";
    } else if (tr_nearby_transfers_restore(n), !tr_nearby_spawn(n, tr_nearby_listen_main, n) ||
               !tr_nearby_spawn(n, tr_nearby_outbox_main, n) ||
               (n->trust && !tr_nearby_spawn(n, tr_nearby_auto_main, n)) ||
               (cfg->discovery && !tr_nearby_spawn(n, tr_nearby_discovery_main, n)) ||
               (cfg->discovery && n->tailnet && !tr_nearby_spawn(n, tr_nearby_tailnet_main, n)) ||
               (reach && !tr_reach_run(n)) || (cfg->discovery && !tr_nearby_ble_start(n))) {
        why = "a thread cannot be started";
    }
    if (!why) return n;
    if (cfg->err && cfg->err_cap) snprintf(cfg->err, cfg->err_cap, "%s", why);
    tr_nearby_stop(n);
    return NULL;
}

void tr_nearby_stop(tr_nearby_t *n) {
    if (!n) return;
    tr_nearby_service_stopping(n);
    pthread_mutex_lock(&n->mu);
    n->stopping = true;
    atomic_store(&n->quit, true);
    if (n->stop_fd >= 0) ring(n->stop_fd);
    while (n->workers > 0) pthread_cond_wait(&n->idle, &n->mu);
    pthread_mutex_unlock(&n->mu);
    destroy(n);
}

/* Everybody on the network can read this. `anonymous`: without our name, for when only paired
 * devices may know it; they show the one they stored. */
tr_mdns_t *tr_nearby_announce(const tr_nearby_t *n, const char *service, const char *ip, uint16_t port, bool anonymous,
                           const char *user) {
    tr_mdns_config_t c = {.port = port, .txt_count = user[0] ? 5 : 4};
    if (anonymous) { /* becomes the name of the address record, which must differ between devices */
        snprintf(c.display_name, sizeof(c.display_name), "GhostDesk-%.8s", n->identity.id);
    } else {
        snprintf(c.display_name, sizeof(c.display_name), "%s", n->name);
    }
    snprintf(c.host_ip, sizeof(c.host_ip), "%s", ip);
    snprintf(c.service, sizeof(c.service), "%s", service);
    snprintf(c.instance, sizeof(c.instance), "GhostDesk %s", n->identity.id);
    snprintf(c.txt[0], sizeof(c.txt[0]), "v=1");
    snprintf(c.txt[1], sizeof(c.txt[1]), "id=%s", n->identity.id);
    snprintf(c.txt[2], sizeof(c.txt[2]), "name=%s", anonymous ? "Lightsout" : n->name);
    snprintf(c.txt[3], sizeof(c.txt[3]), "type=desktop");
    if (user[0]) snprintf(c.txt[4], sizeof(c.txt[4]), "user=%s", user);
    return tr_mdns_start(&c);
}

void tr_nearby_own_user(tr_nearby_t *n, char out[64]) {
    out[0] = '\0';
    if (n->trust) tr_nearby_trust_user(n->trust, out);
}

bool tr_nearby_device_at(tr_nearby_t *n, const char *ip, char out_id[33]) {
    size_t found = 0;
    out_id[0] = '\0';
    pthread_mutex_lock(&n->mu);
    for (size_t i = 0; ip && i < n->device_count; ++i) {
        const tr_nearby_route_t *r = n->devices[i].routes;
        bool there = false;
        for (int k = 0; k < TR_NEARBY_ROUTES; ++k) {
            there = there || (k != TR_NEARBY_BLUETOOTH && r[k].port && strcmp(r[k].ip, ip) == 0);
        }
        if (there && found++ == 0) snprintf(out_id, 33, "%s", n->devices[i].found.id);
    }
    pthread_mutex_unlock(&n->mu);
    if (found != 1) out_id[0] = '\0';
    return found == 1;
}

int tr_nearby_open_listener(uint16_t port, uint16_t *actual) {
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    int one = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_port = htons(port)};
    socklen_t len = sizeof(sa);
    if (bind(fd, (const struct sockaddr *)&sa, sizeof(sa)) != 0 || listen(fd, 16) != 0 ||
        getsockname(fd, (struct sockaddr *)&sa, &len) != 0) {
        close(fd);
        return -1;
    }
    *actual = ntohs(sa.sin_port);
    return fd;
}
