#include "gd_share_internal.h"

#include "gd_transfer_log.h"
#include "tr_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#pragma weak gd_transfer_log_handler
#pragma weak gd_services_transfers

#define CHUNK (64u << 10)
#define BACKLOG (256u << 10) /* little, so that a share taken away stops soon */

/* ---- small things ---- */

uint64_t gd_share_now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

const char *gd_share_str(const tr_jv_t *v) {
    const char *s = tr_jv_str(v, "");
    return tr_jv_is_str(v) && strlen(s) == v->u.str.len ? s : NULL;
}

void gd_share_begin(tr_jb_t *jb, const char *t, int64_t r) {
    tr_jb_init(jb, 128);
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "t", t);
    if (r) tr_jb_kv_int(jb, "r", r);
}

bool gd_share_send(tr_nearby_channel_t *ch, tr_jb_t *jb) {
    tr_jb_obj_end(jb);
    return tr_nearby_channel_json(ch, jb);
}

const char *gd_share_flow(tr_nearby_channel_t *ch, outflow_t *out, int64_t r) {
    if (out->fd < 0 || !out->ready || out->ended) return NULL;
    uint8_t *buf = out->done < out->size ? malloc(CHUNK) : NULL;
    const char *why = out->done < out->size && !buf ? "storage" : NULL;
    while (!why && out->done < out->size && tr_nearby_channel_backlog(ch) < BACKLOG) {
        uint64_t left = out->size - out->done;
        ssize_t n = read(out->fd, buf, left < CHUNK ? (size_t)left : CHUNK);
        /* A file that got shorter cannot be what was announced. */
        if (n <= 0 || !tr_nearby_channel_send(ch, DATA, buf, (size_t)n, false)) why = "storage";
        else out->done += (uint64_t)n;
    }
    free(buf);
    if (!why && out->done == out->size) {
        tr_jb_t jb;
        gd_share_begin(&jb, "end", r);
        (void)gd_share_send(ch, &jb);
        out->ended = true;
    }
    return why;
}

/* ---- the service ---- */

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason,
                                 char **answer_args) {
    gd_folder_t *f = user;
    if (ask->relation == TR_NEARBY_STRANGER) {
        *reason = "unpaired";
        return TR_NEARBY_TURN_AWAY;
    }
    tr_jb_t jb;
    pthread_mutex_lock(&f->mu);
    gd_share_offer_json(f, ask->id, NULL, &jb);
    pthread_mutex_unlock(&f->mu);
    free(*answer_args);
    *answer_args = tr_jb_take(&jb, NULL);
    return TR_NEARBY_LET_IN;
}

static link_t *link_of(gd_folder_t *f, const tr_nearby_channel_t *ch) {
    for (size_t i = 0; i < LINKS_MAX; ++i) {
        if (f->links[i].ch == ch) return &f->links[i];
    }
    return NULL;
}

static void on_open(void *user, tr_nearby_channel_t *ch, const tr_nearby_service_ask_t *ask,
                    const tr_jv_t *answer_args) {
    gd_folder_t *f = user;
    pthread_mutex_lock(&f->mu);
    if (!tr_nearby_channel_incoming(ch) && tr_nearby_channel_tag(ch) == f->seen) {
        gd_share_look_open(f, ch, answer_args);
    } else if (!tr_nearby_channel_incoming(ch)) {
        gd_share_visit_open(f, ch, answer_args);
    } else {
        link_t *l = link_of(f, NULL);
        if (l) {
            l->ch = tr_nearby_channel_ref(ch);
            snprintf(l->device, sizeof(l->device), "%s", ask->id);
            pthread_cond_signal(&f->cond); /* the shares may have changed since judge() */
        } else {
            tr_nearby_channel_close(ch, "full");
        }
    }
    pthread_mutex_unlock(&f->mu);
    gd_services_changed(f->services);
}

/* A channel has one thread, so its link cannot go while that thread works on it. */
static link_t *visitor_of(gd_folder_t *f, const tr_nearby_channel_t *ch) {
    if (!tr_nearby_channel_incoming(ch)) return NULL;
    pthread_mutex_lock(&f->mu);
    link_t *l = link_of(f, ch);
    pthread_mutex_unlock(&f->mu);
    return l;
}

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_folder_t *f = user;
    if (kind != DATA && kind != TR_NEARBY_PACKET_JSON) return;
    tr_jv_t *root = kind == TR_NEARBY_PACKET_JSON ? tr_json_parse((const char *)data, len) : NULL;
    bool changed = false;
    link_t *l = visitor_of(f, ch);
    if (l) {
        pthread_mutex_lock(&l->io);
        gd_share_from_visitor(f, l, kind, data, len, root);
        const bool moving = l->r != 0;
        pthread_mutex_unlock(&l->io);
        if (moving) {
            pthread_mutex_lock(&f->mu);
            pthread_cond_signal(&f->cond);
            pthread_mutex_unlock(&f->mu);
        }
    } else {
        pthread_mutex_lock(&f->mu);
        if (ch == f->visit.ch) {
            gd_share_visit_packet(f, kind, data, len, root);
            changed = kind != DATA; /* bytes are told by the clock */
            if (changed) pthread_cond_signal(&f->cond); /* "ready" lets the clock send */
        }
        pthread_mutex_unlock(&f->mu);
    }
    tr_json_free(root);
    if (changed) gd_services_changed(f->services);
}

/* With `io` and the lock held. */
static void forget(link_t *l) {
    gd_share_drop(l);
    free(l->offer);
    tr_nearby_channel_unref(l->ch);
    l->offer = NULL;
    l->ch = NULL;
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_folder_t *f = user;
    link_t *l = visitor_of(f, ch);
    if (l) {
        pthread_mutex_lock(&l->io);
        gd_share_drop(l); /* its disk work, before the big lock */
        pthread_mutex_lock(&f->mu);
        forget(l);
        pthread_mutex_unlock(&f->mu);
        pthread_mutex_unlock(&l->io);
    } else if (!tr_nearby_channel_incoming(ch)) {
        pthread_mutex_lock(&f->mu);
        if (tr_nearby_channel_tag(ch) == f->seen) gd_share_look_closed(f, ch, reason);
        else if (strcmp(f->visit.channel, tr_nearby_channel_id(ch)) == 0) gd_share_visit_closed(f, reason);
        pthread_mutex_unlock(&f->mu);
    }
    gd_services_changed(f->services);
}

/* ---- the clock ---- */

/* Sends what waits, and ends the transfers of shares that were taken away. */
static void *tick_main(void *arg) {
    gd_folder_t *f = arg;
    uint64_t told_at = 0;
    pthread_mutex_lock(&f->mu);
    while (!atomic_load(&f->stopping)) {
        bool sending = false;
        for (size_t i = 0; i < LINKS_MAX; ++i) {
            if (f->links[i].ch && gd_share_link_tick(f, &f->links[i])) sending = true;
        }
        const uint64_t now = gd_share_now_ms();
        gd_share_visit_tick(f);
        gd_share_look_tick(f);
        sending = sending || (f->visit.out.fd >= 0 && f->visit.out.ready && !f->visit.out.ended);
        bool changed = f->progress && now - told_at >= 250;
        if (changed) {
            f->progress = false;
            told_at = now;
        }
        if (changed || sending) {
            pthread_mutex_unlock(&f->mu);
            if (changed) gd_services_changed(f->services);
            if (sending) usleep(4000);
            pthread_mutex_lock(&f->mu);
        } else {
            struct timespec ts;
            clock_gettime(CLOCK_MONOTONIC, &ts);
            ts.tv_nsec += 100 * 1000000;
            if (ts.tv_nsec >= 1000000000) ts.tv_sec++, ts.tv_nsec -= 1000000000;
            pthread_cond_timedwait(&f->cond, &f->mu, &ts);
        }
    }
    pthread_mutex_unlock(&f->mu);
    return NULL;
}

static bool is_stopping(void *user) { return atomic_load(&((gd_folder_t *)user)->stopping); }

/* Once, at the start: uploads that a stop or a crash left behind. */
static void *clean_main(void *arg) {
    gd_folder_t *f = arg;
    for (size_t i = 0; i < GD_SHARES_MAX && !is_stopping(f); ++i) {
        char path[PATH_MAX] = "";
        pthread_mutex_lock(&f->mu);
        if (i < f->store.count) snprintf(path, sizeof(path), "%s", f->store.list[i].path);
        pthread_mutex_unlock(&f->mu);
        int root = path[0] ? gd_share_open_root(path) : -1;
        if (root < 0) continue;
        gd_share_clean(root, is_stopping, f);
        close(root);
    }
    return NULL;
}

/* ---- life ---- */

static void destroy(gd_folder_t *f) {
    for (size_t i = 0; i < LINKS_MAX; ++i) {
        if (f->links[i].ch) forget(&f->links[i]);
        pthread_mutex_destroy(&f->links[i].io);
    }
    gd_share_visit_reset(f);
    free(f->visit.ref);
    free(f->seen);
    tr_transfer_destroy(f->transfer);
    pthread_cond_destroy(&f->cond);
    pthread_mutex_destroy(&f->mu);
    free(f);
}

/* After the nearby engine stopped, so no channel calls back any more. */
static void stop(void *self) {
    gd_folder_t *f = self;
    atomic_store(&f->stopping, true);
    pthread_mutex_lock(&f->mu);
    pthread_cond_signal(&f->cond);
    pthread_mutex_unlock(&f->mu);
    pthread_join(f->tick, NULL);
    if (f->cleaning) pthread_join(f->cleaner, NULL);
    if (f->picking) pthread_join(f->picker, NULL);
    destroy(f);
}

gd_folder_t *gd_share_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    gd_folder_t *f = calloc(1, sizeof(*f));
    char config[PATH_MAX - 32], file[PATH_MAX];
    if (!f || !tr_settings_config_dir(config, sizeof(config)) ||
        !(f->seen = calloc(TR_NEARBY_DEVICES_MAX, sizeof(*f->seen))) || !(f->transfer = tr_transfer_create())) {
        if (f) free(f->seen);
        free(f);
        return NULL;
    }
    for (size_t i = 0; i < LINKS_MAX; ++i) {
        f->links[i].out.fd = f->links[i].put.fd = f->links[i].put.dir = -1;
        pthread_mutex_init(&f->links[i].io, NULL);
    }
    f->visit.out.fd = f->visit.down.fd = -1;
    f->services = s;
    f->n = gd_services_nearby(s);
    f->trust = trust;
    pthread_mutex_init(&f->mu, NULL);
    pthread_condattr_t attr;
    pthread_condattr_init(&attr);
    pthread_condattr_setclock(&attr, CLOCK_MONOTONIC);
    pthread_cond_init(&f->cond, &attr);
    pthread_condattr_destroy(&attr);
    (void)mkdir(config, 0700);
    snprintf(file, sizeof(file), "%s/shares.json", config);
    gd_share_store_load(&f->store, file);
    snprintf(file, sizeof(file), "%s/shared-with-me.json", config);
    gd_share_look_load(f, file);
    if (gd_transfer_log_handler && gd_services_transfers) {
        gd_transfer_log_handler(gd_services_transfers(s), "folder", gd_share_transfer, f);
    }
    if (pthread_create(&f->tick, NULL, tick_main, f) != 0) {
        destroy(f);
        return NULL;
    }
    f->cleaning = pthread_create(&f->cleaner, NULL, clean_main, f) == 0;
    const gd_service_ops_t ops = {.name = SERVICE, .state = gd_share_state, .action = gd_share_action, .stop = stop};
    if (!gd_services_add(s, &ops, f)) {
        stop(f);
        return NULL;
    }
    return f;
}

void gd_share_serve(gd_folder_t *f) {
    const tr_nearby_service_t service = {.name = SERVICE, .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = f};
    if (!tr_nearby_service_add(f->n, &service)) fprintf(stderr, "Shared folders: the service could not be added\n");
}
