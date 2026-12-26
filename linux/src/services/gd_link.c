#include "gd_link_internal.h"

#include "nearby/tr_nearby_direct.h"
#include "util/gd_hotspot.h"

#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define TICK_MS 250
#define ASK_MS 75000 /* longer than any device waits for its owner */

int gd_link_setup_ms = 30000;
static int g_idle_ms = 60000;

int64_t gd_link_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- the session; with the lock held ---- */

void gd_link_end_locked(gd_link_t *l, const char *why) {
    if (l->state == LINK_OFF || l->state == LINK_ENDING) return;
    l->state = LINK_ENDING;
    snprintf(l->why, sizeof(l->why), "%s", why);
    atomic_store(&l->cancel, true);
    if (l->ch) tr_nearby_channel_close(l->ch, why);
    pthread_cond_broadcast(&l->cond);
}

/* Tells the other side why, then ends. */
void gd_link_fail_locked(gd_link_t *l, const char *why) {
    if (l->ch) {
        tr_jb_t jb;
        tr_jb_init(&jb, 64);
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "t", "fail");
        tr_jb_kv_str(&jb, "why", why);
        tr_jb_obj_end(&jb);
        (void)tr_nearby_channel_json(l->ch, &jb);
    }
    gd_link_end_locked(l, why);
}

bool gd_link_begin_locked(gd_link_t *l, const char *device, const char *name, const char *type, bool asker) {
    if (l->state != LINK_OFF || !l->running) return false;
    l->gen++;
    l->state = asker ? LINK_ASKING : LINK_STARTING;
    l->asker = asker;
    l->hosting = false;
    l->job = JOB_NONE;
    l->why[0] = l->channel[0] = l->ssid[0] = l->ip[0] = '\0';
    l->port = 0;
    l->deadline_ms = gd_link_now_ms() + (asker ? ASK_MS : gd_link_setup_ms);
    snprintf(l->device, sizeof(l->device), "%s", device);
    snprintf(l->name, sizeof(l->name), "%s", name);
    snprintf(l->type, sizeof(l->type), "%s", type);
    atomic_store(&l->cancel, false);
    return true;
}

void gd_link_up_locked(gd_link_t *l) {
    l->state = LINK_UP;
    l->up_gen = l->gen;
    l->used_ms = gd_link_now_ms();
    pthread_cond_broadcast(&l->cond);
}

/* The 16 characters of a password, or the 4 of a network's name. */
bool gd_link_random_word(char *out, size_t len) {
    static const char set[] = "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnpqrstuvwxyz23456789";
    for (size_t i = 0; i < len;) {
        unsigned char r;
        if (RAND_bytes(&r, 1) != 1) return false;
        if (r < 256 - 256 % (sizeof(set) - 1)) out[i++] = set[r % (sizeof(set) - 1)];
    }
    out[len] = '\0';
    return true;
}

static void send_net(tr_nearby_channel_t *ch, const char *ssid, const char *pass, uint16_t port) {
    tr_jb_t jb;
    tr_jb_init(&jb, 192);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", "net");
    tr_jb_kv_str(&jb, "ssid", ssid);
    tr_jb_kv_str(&jb, "pass", pass);
    tr_jb_kv_uint(&jb, "port", port);
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(ch, &jb);
}

static void send_up(tr_nearby_channel_t *ch, const char *ip, uint16_t port) {
    tr_jb_t jb;
    tr_jb_init(&jb, 96);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", "up");
    if (ip) {
        tr_jb_kv_str(&jb, "ip", ip);
        tr_jb_kv_uint(&jb, "port", port);
    }
    tr_jb_obj_end(&jb);
    (void)tr_nearby_channel_json(ch, &jb);
}

/* ---- the worker: everything that takes time ---- */

/* Right after a network appears, the first try may be too early. */
static bool reach(gd_link_t *l, const char *device, const char *name, const char *type, const char *ip,
                  uint16_t port, char own[46]) {
    for (int i = 0; i < 4 && !atomic_load(&l->cancel); ++i) {
        if (i) usleep(500000);
        if (tr_nearby_direct_add(l->n, device, name, type, ip, port, own)) return true;
    }
    return false;
}

/* Called with the lock held, which it gives up while it works. */
static void run_job(gd_link_t *l) {
    const link_job_t job = l->job;
    l->job = JOB_NONE;
    const uint64_t gen = l->gen;
    char device[sizeof(l->device)], name[sizeof(l->name)], type[sizeof(l->type)];
    char ssid[sizeof(l->ssid)], pass[sizeof(l->pass)], ip[sizeof(l->ip)], own[46] = "";
    const uint16_t peer_port = l->port;
    memcpy(device, l->device, sizeof(device));
    memcpy(name, l->name, sizeof(name));
    memcpy(type, l->type, sizeof(type));
    memcpy(ssid, l->ssid, sizeof(ssid));
    memcpy(pass, l->pass, sizeof(pass));
    memcpy(ip, l->ip, sizeof(ip));
    pthread_mutex_unlock(&l->mu);

    const uint16_t port = tr_nearby_port(l->n);
    bool ok = true, reached = false;
    if (job == JOB_OPEN) {
        ok = port != 0 && gd_hotspot_open(ssid, pass, &l->cancel, own);
    } else if (job == JOB_JOIN) {
        ok = gd_hotspot_join(ssid, pass, &l->cancel, ip);
        reached = ok && reach(l, device, name, type, ip, peer_port, own);
    } else if (job == JOB_VERIFY) {
        reached = reach(l, device, name, type, ip, peer_port, NULL);
    }

    pthread_mutex_lock(&l->mu);
    if (l->gen == gen && l->state == LINK_STARTING && l->ch) {
        if (job == JOB_OPEN) {
            if (ok) send_net(l->ch, ssid, pass, port);
            else gd_link_fail_locked(l, "radio");
        } else if (job == JOB_JOIN) {
            if (reached) send_up(l->ch, own, port);
            else gd_link_fail_locked(l, ok ? "timeout" : "radio");
        } else if (job == JOB_VERIFY) {
            /* The side that asked needs the route; for the other one it is a gain. */
            if (reached || !l->asker) {
                send_up(l->ch, NULL, 0);
                gd_link_up_locked(l);
            } else {
                gd_link_fail_locked(l, "timeout");
            }
        }
    }
    OPENSSL_cleanse(pass, sizeof(pass));
}

/* Undoes the session's network. Called with the lock held, which it gives up meanwhile. */
static void tear_down(gd_link_t *l, bool engine) {
    char device[sizeof(l->device)];
    memcpy(device, l->device, sizeof(device));
    tr_nearby_channel_t *ch = l->ch;
    l->ch = NULL;
    l->job = JOB_NONE;
    OPENSSL_cleanse(l->pass, sizeof(l->pass));
    pthread_mutex_unlock(&l->mu);
    tr_nearby_channel_unref(ch);
    if (engine) tr_nearby_direct_drop(l->n, device);
    gd_hotspot_close();
    pthread_mutex_lock(&l->mu);
    l->state = LINK_OFF;
    pthread_cond_broadcast(&l->cond);
}

static void *worker_main(void *arg) {
    gd_link_t *l = arg;
    struct pollfd stop = {.fd = tr_nearby_stop_fd(l->n), .events = POLLIN};
    pthread_mutex_lock(&l->mu);
    for (;;) {
        if (poll(&stop, 1, 0) > 0) {
            gd_link_end_locked(l, "ended");
            if (l->state == LINK_ENDING) tear_down(l, true);
            break;
        }
        if (l->state == LINK_ENDING) {
            tear_down(l, true);
            pthread_mutex_unlock(&l->mu);
            gd_services_changed(l->services);
            pthread_mutex_lock(&l->mu);
            continue;
        }
        if (l->job != JOB_NONE) {
            run_job(l);
            pthread_mutex_unlock(&l->mu);
            gd_services_changed(l->services);
            pthread_mutex_lock(&l->mu);
            continue;
        }
        const int64_t now = gd_link_now_ms();
        if ((l->state == LINK_ASKING || l->state == LINK_STARTING) && now >= l->deadline_ms) {
            gd_link_fail_locked(l, "timeout");
            continue;
        }
        if (l->state == LINK_UP && l->hosting) {
            const uint64_t gen = l->gen;
            char device[sizeof(l->device)];
            memcpy(device, l->device, sizeof(device));
            bool (*screen)(void *) = l->screen;
            void *user = l->screen_user;
            pthread_mutex_unlock(&l->mu);
            const bool busy = tr_nearby_direct_busy(l->n, device) || (screen && screen(user));
            pthread_mutex_lock(&l->mu);
            if (l->gen != gen || l->state != LINK_UP) continue;
            if (busy) l->used_ms = now;
            else if (now - l->used_ms >= g_idle_ms) gd_link_end_locked(l, "ended");
            if (l->state != LINK_UP) continue;
        }
        struct timespec until;
        clock_gettime(CLOCK_MONOTONIC, &until);
        until.tv_nsec += TICK_MS * 1000000L;
        if (until.tv_nsec >= 1000000000L) until.tv_nsec -= 1000000000L, ++until.tv_sec;
        (void)pthread_cond_timedwait(&l->cond, &l->mu, &until);
    }
    l->running = false;
    pthread_cond_broadcast(&l->cond);
    pthread_mutex_unlock(&l->mu);
    tr_nearby_service_done(l->n); /* the last use of `l` and of the engine */
    return NULL;
}

/* ---- the asking side ---- */

bool gd_link_upgrade(gd_link_t *l, const char *device_id) {
    gd_wifi_t wifi;
    if (!gd_hotspot_probe(&wifi)) return false;
    pthread_mutex_lock(&l->mu);
    while (l->state == LINK_ENDING && l->running) pthread_cond_wait(&l->cond, &l->mu);
    const bool same = l->state != LINK_OFF && strcmp(l->device, device_id) == 0;
    uint64_t gen = l->gen;
    bool started = false;
    if (!same && gd_link_begin_locked(l, device_id, "", "desktop", true)) {
        gen = l->gen;
        started = true;
    } else if (!same) {
        pthread_mutex_unlock(&l->mu);
        return false;
    }
    pthread_mutex_unlock(&l->mu);

    if (started) {
        /* A computer in use of its Wi-Fi offers to leave it too: its owner started this. */
        char args[96], id[17], err[128];
        snprintf(args, sizeof(args), "{\"op\":\"wifi\",\"can\":[%s\"join\"],\"inuse\":%s}",
                 wifi.can_host ? "\"host\"," : "", wifi.prior[0] && !wifi.wired ? "true" : "false");
        const bool open = tr_nearby_channel_open(l->n, device_id, SERVICE, args, NULL, id, err, sizeof(err));
        pthread_mutex_lock(&l->mu);
        if (l->gen == gen && l->state != LINK_OFF) {
            if (open) memcpy(l->channel, id, sizeof(l->channel));
            else gd_link_end_locked(l, "radio");
        }
        pthread_mutex_unlock(&l->mu);
        gd_services_changed(l->services);
    }

    pthread_mutex_lock(&l->mu);
    while (l->gen == gen && l->running && (l->state == LINK_ASKING || l->state == LINK_STARTING)) {
        pthread_cond_wait(&l->cond, &l->mu);
    }
    const bool up = l->up_gen == gen;
    if (up) l->used_ms = gd_link_now_ms();
    pthread_mutex_unlock(&l->mu);
    return up;
}

static bool fast_hook(void *user, const char *device_id) { return gd_link_upgrade(user, device_id); }

/* ---- the registry ---- */

static void state(void *self, tr_jb_t *jb) {
    gd_link_t *l = self;
    static const char *const words[] = {"off", "asking", "starting", "up", "ending"};
    pthread_mutex_lock(&l->mu);
    tr_jb_kv_str(jb, "state", words[l->state]);
    tr_jb_kv_str(jb, "device", l->state == LINK_OFF && !l->why[0] ? "" : l->device);
    tr_jb_kv_str(jb, "name", l->name);
    tr_jb_kv_bool(jb, "hosting", l->hosting);
    tr_jb_kv_str(jb, "why", l->why);
    pthread_mutex_unlock(&l->mu);
}

static int action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_link_t *l = self;
    (void)body, (void)out;
    if (strcmp(what, "cancel") != 0) {
        snprintf(err, cap, "Endpoint not implemented");
        return 404;
    }
    pthread_mutex_lock(&l->mu);
    gd_link_end_locked(l, "ended");
    pthread_mutex_unlock(&l->mu);
    gd_services_changed(l->services);
    return 200;
}

/* After the engine stopped, which waited for the worker. */
static void stop(void *self) {
    gd_link_t *l = self;
    tr_nearby_channel_unref(l->ch);
    pthread_cond_destroy(&l->cond);
    pthread_mutex_destroy(&l->mu);
    free(l);
}

gd_link_t *gd_link_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    gd_link_t *l = calloc(1, sizeof(*l));
    if (!l) return NULL;
    l->services = s;
    l->n = gd_services_nearby(s);
    l->trust = trust;
    pthread_mutex_init(&l->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&l->cond, &attr);
    pthread_condattr_destroy(&attr);
    gd_hotspot_close(); /* left by a crash */
    const gd_service_ops_t ops = {.name = SERVICE, .state = state, .action = action, .stop = stop};
    if (!gd_services_add(s, &ops, l)) {
        stop(l);
        return NULL;
    }
    return l;
}

void gd_link_serve(gd_link_t *l) {
    const tr_nearby_service_t service = {.name = SERVICE, .judge = gd_link_judge, .on_open = gd_link_on_open,
                                         .on_packet = gd_link_on_packet, .on_close = gd_link_on_close, .user = l};
    pthread_mutex_lock(&l->mu);
    l->running = true;
    pthread_mutex_unlock(&l->mu);
    if (!tr_nearby_service_spawn(l->n, worker_main, l)) {
        pthread_mutex_lock(&l->mu);
        l->running = false;
        pthread_mutex_unlock(&l->mu);
        return;
    }
    if (!tr_nearby_service_add(l->n, &service)) {
        fprintf(stderr, "Direct Wi-Fi: the service could not be added\n");
        return;
    }
    tr_nearby_set_fast_hook(l->n, fast_hook, l);
}

void gd_link_screen_probe(gd_link_t *l, bool (*fn)(void *user), void *user) {
    pthread_mutex_lock(&l->mu);
    l->screen = fn;
    l->screen_user = user;
    pthread_mutex_unlock(&l->mu);
}

#ifdef GD_LINK_TEST_HOOKS
void gd_link_test_times(int setup_ms, int idle_ms) {
    gd_link_setup_ms = setup_ms;
    g_idle_ms = idle_ms;
}
#endif
