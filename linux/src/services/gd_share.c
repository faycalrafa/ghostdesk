#include "gd_share_internal.h"

#include "tr_settings.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define CHUNK (64u << 10)
#define BACKLOG (256u << 10) /* little, so that a share taken away stops soon */
#define PAGE_BYTES 56000     /* of "entries", under the size of one JSON packet */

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

/* ---- the sharing side ---- */

static void reply_no(tr_nearby_channel_t *ch, int64_t r, const char *why) {
    tr_jb_t jb;
    gd_share_begin(&jb, "no", r);
    tr_jb_kv_str(&jb, "why", why);
    (void)gd_share_send(ch, &jb);
}

static void reply_ok(tr_nearby_channel_t *ch, int64_t r, const char *name) {
    tr_jb_t jb;
    gd_share_begin(&jb, "ok", r);
    if (name) tr_jb_kv_str(&jb, "name", name);
    (void)gd_share_send(ch, &jb);
}

/* Forgets the transfer of this device; what was half written goes. */
static void drop(link_t *l) {
    if (l->out.fd >= 0) close(l->out.fd);
    l->out = (outflow_t){.fd = -1};
    gd_share_put_abort(&l->put);
    l->r = 0;
}

static void fail(link_t *l, const char *why) {
    reply_no(l->ch, l->r, why);
    drop(l);
}

/* The share this device may use for `t`, or NULL. Asked anew at every request. */
static const gd_share_t *permitted(gd_folder_t *f, const link_t *l, const char *id, const char *t, bool replace) {
    const gd_share_t *s = id ? gd_share_store_find(&f->store, id) : NULL;
    return s && gd_share_store_names(s, l->device) && gd_share_allowed(s->level, t, replace) ? s : NULL;
}

static bool still(gd_folder_t *f, const link_t *l) {
    return permitted(f, l, l->share, l->upload ? "put" : "get", l->replace) != NULL;
}

static const char *list(link_t *l, int root, const char *path, const tr_jv_t *request, int64_t r) {
    const tr_jv_t *v = tr_jv_get(request, "after");
    const char *after = v ? gd_share_str(v) : "";
    if (!after) return "name";
    gd_share_entry_t *entries = malloc(GD_SHARE_PAGE * sizeof(*entries));
    size_t count = 0;
    bool more = false;
    const char *why = entries ? gd_share_list(root, path, after, entries, &count, &more) : "storage";
    if (!why) {
        tr_jb_t jb;
        gd_share_begin(&jb, "entries", r);
        tr_jb_kv_arr_begin(&jb, "list");
        for (size_t i = 0; i < count; ++i) {
            if (jb.len > PAGE_BYTES) { /* the rest after this one */
                more = true;
                break;
            }
            tr_jb_obj_begin(&jb);
            tr_jb_kv_str(&jb, "name", entries[i].name);
            tr_jb_kv_bool(&jb, "dir", entries[i].dir);
            tr_jb_kv_uint(&jb, "size", entries[i].size);
            tr_jb_kv_int(&jb, "mtime", entries[i].mtime);
            tr_jb_obj_end(&jb);
        }
        tr_jb_arr_end(&jb);
        tr_jb_kv_bool(&jb, "more", more);
        (void)gd_share_send(l->ch, &jb);
    }
    free(entries);
    return why;
}

static const char *start_get(link_t *l, int root, const char *path, int64_t r) {
    int fd;
    uint64_t size;
    const char *why = gd_share_get(root, path, &fd, &size);
    if (why) return why;
    l->r = r;
    l->upload = l->replace = false;
    l->out = (outflow_t){.fd = fd, .size = size, .ready = true};
    l->moved_ms = gd_share_now_ms();
    tr_jb_t jb;
    gd_share_begin(&jb, "file", r);
    tr_jb_kv_uint(&jb, "size", size);
    (void)gd_share_send(l->ch, &jb);
    return NULL;
}

static const char *start_put(link_t *l, int root, const char *path, const tr_jv_t *request, int64_t r,
                             bool replace) {
    const tr_jv_t *size = tr_jv_get(request, "size");
    if (!tr_jv_is_int(size) || tr_jv_i64(size, -1) < 0) return "storage";
    const char *why = gd_share_put_begin(root, path, (uint64_t)tr_jv_i64(size, 0), replace, &l->put);
    if (why) return why;
    l->r = r;
    l->upload = true;
    l->replace = replace;
    l->moved_ms = gd_share_now_ms();
    tr_jb_t jb;
    gd_share_begin(&jb, "ready", r);
    (void)gd_share_send(l->ch, &jb);
    return NULL;
}

/* One request on a path: checked, then done. */
static const char *serve(gd_folder_t *f, link_t *l, const char *t, const tr_jv_t *request, int64_t r) {
    const char *id = gd_share_str(tr_jv_get(request, "share"));
    const bool replace = tr_jv_bool(tr_jv_get(request, "replace"), false);
    const gd_share_t *s = permitted(f, l, id, t, replace);
    if (!s) return "permission";
    const char *path = gd_share_str(tr_jv_get(request, "path"));
    if (!path || !gd_share_path_ok(path, strlen(path))) return "name";
    const bool transfer = !strcmp(t, "get") || !strcmp(t, "put");
    if (transfer && l->r) return "busy"; /* one at a time */
    int root = gd_share_open_root(s->path);
    if (root < 0) return "missing";
    const char *why = NULL;
    char name[GD_SHARE_NAME_BYTES];
    if (!strcmp(t, "list")) {
        why = list(l, root, path, request, r);
    } else if (!strcmp(t, "get")) {
        why = start_get(l, root, path, r);
    } else if (!strcmp(t, "put")) {
        why = start_put(l, root, path, request, r, replace);
    } else if (!strcmp(t, "mkdir")) {
        if (!(why = gd_share_mkdir(root, path, name))) reply_ok(l->ch, r, name);
    } else if (!strcmp(t, "rename")) {
        const char *to = gd_share_str(tr_jv_get(request, "to"));
        why = to && to[0] && gd_share_path_ok(to, strlen(to)) ? gd_share_rename(root, path, to) : "name";
        if (!why) reply_ok(l->ch, r, NULL);
    } else if (!(why = gd_share_delete(root, path, tr_jv_bool(tr_jv_get(request, "recursive"), false)))) {
        reply_ok(l->ch, r, NULL);
    }
    if (l->r == r) snprintf(l->share, sizeof(l->share), "%s", s->id); /* of the transfer it began */
    close(root);
    return why;
}

static void from_visitor(gd_folder_t *f, link_t *l, uint8_t kind, const uint8_t *data, size_t len,
                         const tr_jv_t *root) {
    if (kind == DATA) {
        if (!l->r || !l->upload) return; /* left over from an upload that was refused */
        const char *why = still(f, l) ? gd_share_put_write(&l->put, data, len) : "permission";
        if (why) fail(l, why);
        else if (len) l->moved_ms = gd_share_now_ms();
        return;
    }
    const char *t = gd_share_str(tr_jv_get(root, "t"));
    const tr_jv_t *rv = tr_jv_get(root, "r");
    const int64_t r = tr_jv_i64(rv, 0);
    if (!t || !tr_jv_is_int(rv) || r < 1 || r > R_MAX) return;
    if (!strcmp(t, "cancel")) {
        if (l->r == r) drop(l);
    } else if (!strcmp(t, "end")) {
        if (l->r != r || !l->upload) return;
        char name[GD_SHARE_NAME_BYTES];
        const char *why = still(f, l) ? gd_share_put_finish(&l->put, name) : "permission";
        if (why) fail(l, why);
        else {
            reply_ok(l->ch, r, name);
            drop(l);
        }
    } else if (!strcmp(t, "list") || !strcmp(t, "get") || !strcmp(t, "put") || !strcmp(t, "mkdir") ||
               !strcmp(t, "rename") || !strcmp(t, "delete")) {
        const char *why = serve(f, l, t, root, r);
        if (why) reply_no(l->ch, r, why);
    }
}

static void offer_json(gd_folder_t *f, const char *device, const char *t, tr_jb_t *jb) {
    if (t) gd_share_begin(jb, t, 0);
    else {
        tr_jb_init(jb, 128);
        tr_jb_obj_begin(jb);
    }
    gd_share_store_offer(&f->store, device, jb);
    tr_jb_obj_end(jb);
}

/* Tells a device its shares when they are not what it was told. */
static void tell(gd_folder_t *f, link_t *l) {
    tr_jb_t jb;
    offer_json(f, l->device, "shares", &jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (json && (!l->offer || strcmp(json, l->offer) != 0) &&
        tr_nearby_channel_send(l->ch, TR_NEARBY_PACKET_JSON, json, len, false)) {
        free(l->offer);
        l->offer = json;
        json = NULL;
    }
    free(json);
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
    offer_json(f, ask->id, NULL, &jb);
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
    if (!tr_nearby_channel_incoming(ch)) {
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

static void on_packet(void *user, tr_nearby_channel_t *ch, uint8_t kind, const uint8_t *data, size_t len) {
    gd_folder_t *f = user;
    if (kind != DATA && kind != TR_NEARBY_PACKET_JSON) return;
    tr_jv_t *root = kind == TR_NEARBY_PACKET_JSON ? tr_json_parse((const char *)data, len) : NULL;
    bool changed = false;
    pthread_mutex_lock(&f->mu);
    if (ch == f->visit.ch) {
        gd_share_visit_packet(f, kind, data, len, root);
        changed = kind != DATA; /* bytes are told by the clock */
        if (changed) pthread_cond_signal(&f->cond); /* "ready" lets the clock send */
    } else if (tr_nearby_channel_incoming(ch)) {
        link_t *l = link_of(f, ch);
        if (l) from_visitor(f, l, kind, data, len, root);
        if (l && l->r) pthread_cond_signal(&f->cond);
    }
    pthread_mutex_unlock(&f->mu);
    tr_json_free(root);
    if (changed) gd_services_changed(f->services);
}

static void forget(link_t *l) {
    drop(l);
    free(l->offer);
    tr_nearby_channel_unref(l->ch);
    l->offer = NULL;
    l->ch = NULL;
}

static void on_close(void *user, tr_nearby_channel_t *ch, const char *reason) {
    gd_folder_t *f = user;
    pthread_mutex_lock(&f->mu);
    link_t *l = tr_nearby_channel_incoming(ch) ? link_of(f, ch) : NULL;
    if (l) forget(l);
    else if (!tr_nearby_channel_incoming(ch) && strcmp(f->visit.channel, tr_nearby_channel_id(ch)) == 0) {
        gd_share_visit_closed(f, reason);
    }
    pthread_mutex_unlock(&f->mu);
    gd_services_changed(f->services);
}

/* ---- the clock ---- */

/* Sends what waits, and ends the transfers of shares that were taken away. */
static void *tick_main(void *arg) {
    gd_folder_t *f = arg;
    uint64_t told_at = 0;
    pthread_mutex_lock(&f->mu);
    while (!atomic_load(&f->stopping)) {
        uint64_t now = gd_share_now_ms();
        bool sending = false;
        for (size_t i = 0; i < LINKS_MAX; ++i) {
            link_t *l = &f->links[i];
            if (!l->ch) continue;
            tell(f, l);
            if (!l->r) continue;
            if (!still(f, l)) {
                fail(l, "permission");
                continue;
            }
            const uint64_t before = l->out.done;
            const char *why = gd_share_flow(l->ch, &l->out, l->r);
            if (l->out.done != before) l->moved_ms = now;
            if (why || now - l->moved_ms >= IDLE_MS) fail(l, why ? why : "storage");
            else if (l->out.ended) drop(l);
            else if (l->out.fd >= 0) sending = true;
        }
        gd_share_visit_tick(f);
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
    }
    gd_share_visit_reset(f);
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
    if (!f || !tr_settings_config_dir(config, sizeof(config)) || !(f->transfer = tr_transfer_create())) {
        free(f);
        return NULL;
    }
    for (size_t i = 0; i < LINKS_MAX; ++i) {
        f->links[i].out.fd = f->links[i].put.fd = f->links[i].put.dir = -1;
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
