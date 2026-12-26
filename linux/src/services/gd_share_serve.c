#include "gd_share_internal.h"

#include "gd_cast.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* The sharing side: what another device asks of the folders of this computer, and the bytes that
 * go and come for it. Disk work happens with the link's own lock held, never the big one. */

#define PAGE_BYTES 56000 /* of "entries", under the size of one JSON packet */

/* Weak: a build or test without the cast service answers "missing" to "play". */
#pragma weak gd_services_cast
#pragma weak gd_cast_play_fd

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

void gd_share_drop(link_t *l) {
    if (l->out.fd >= 0) close(l->out.fd);
    l->out = (outflow_t){.fd = -1};
    gd_share_put_abort(&l->put);
    l->r = 0;
}

static void fail(link_t *l, const char *why) {
    reply_no(l->ch, l->r, why);
    gd_share_drop(l);
}

/* The share this device may use for `t`, or NULL. Asked anew at every request. */
static const gd_share_t *permitted(gd_folder_t *f, const link_t *l, const char *id, const char *t, bool replace) {
    const gd_share_t *s = id ? gd_share_store_find(&f->store, id) : NULL;
    return s && gd_share_store_names(s, l->device) && gd_share_allowed(s->level, t, replace) ? s : NULL;
}

static bool still(gd_folder_t *f, const link_t *l) {
    return permitted(f, l, l->share, l->upload ? "put" : "get", l->replace) != NULL;
}

/* The same two, for who does not hold the lock. */
static bool may(gd_folder_t *f, const link_t *l, const char *id, const char *t, bool replace) {
    pthread_mutex_lock(&f->mu);
    const bool yes = permitted(f, l, id, t, replace) != NULL;
    pthread_mutex_unlock(&f->mu);
    return yes;
}

static bool may_still(gd_folder_t *f, const link_t *l) {
    pthread_mutex_lock(&f->mu);
    const bool yes = still(f, l);
    pthread_mutex_unlock(&f->mu);
    return yes;
}

static const char *list(gd_folder_t *f, link_t *l, const char *id, int root, const char *path,
                        const tr_jv_t *request, int64_t r) {
    const tr_jv_t *v = tr_jv_get(request, "after");
    const char *after = v ? gd_share_str(v) : "";
    if (!after) return "name";
    gd_share_entry_t *entries = malloc(GD_SHARE_PAGE * sizeof(*entries));
    size_t count = 0;
    bool more = false;
    const char *why = entries ? gd_share_list(root, path, after, entries, &count, &more) : "storage";
    if (!why && !may(f, l, id, "list", false)) why = "permission"; /* taken away meanwhile */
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

static const char *start_get(gd_folder_t *f, link_t *l, const char *id, int root, const char *path, int64_t r) {
    int fd;
    uint64_t size;
    const char *why = gd_share_get(root, path, &fd, &size);
    if (why) return why;
    if (!may(f, l, id, "get", false)) {
        close(fd);
        return "permission";
    }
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

/* The file is cast to the device that asked for it: no bytes go through this channel. */
static const char *play(gd_folder_t *f, link_t *l, const char *id, int root, const char *path, int64_t r) {
    gd_cast_t *cast = gd_services_cast && gd_cast_play_fd ? gd_services_cast(f->services) : NULL;
    if (!cast) return "missing";
    int fd;
    uint64_t size;
    const char *why = gd_share_get(root, path, &fd, &size);
    if (why) return why;
    if (!may(f, l, id, "get", false)) {
        close(fd);
        return "permission";
    }
    const char *slash = strrchr(path, '/');
    const char *name = slash ? slash + 1 : path;
    const int result = gd_cast_play_fd(cast, l->device, fd, name); /* owns fd */
    if (result) return result == 1 ? "busy" : "missing";
    reply_ok(l->ch, r, name);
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

typedef struct {
    gd_folder_t *f;
    const link_t *l;
    const char *id;
} deletion_t;

static bool delete_stops(void *user) {
    const deletion_t *d = user;
    return atomic_load(&d->f->stopping) || !may(d->f, d->l, d->id, "delete", false);
}

/* One request on a path: checked, then done. */
static const char *serve(gd_folder_t *f, link_t *l, const char *t, const tr_jv_t *request, int64_t r) {
    if (strcmp(t, "list") != 0 && tr_nearby_channel_via_bluetooth(l->ch)) return "slow";
    const char *asked = gd_share_str(tr_jv_get(request, "share"));
    const bool replace = tr_jv_bool(tr_jv_get(request, "replace"), false);
    char folder[PATH_MAX], id[GD_SHARE_ID_LEN + 1];
    pthread_mutex_lock(&f->mu); /* the share may change once the lock is gone: copied */
    const gd_share_t *s = permitted(f, l, asked, !strcmp(t, "play") ? "get" : t, replace);
    if (s) {
        snprintf(folder, sizeof(folder), "%s", s->path);
        snprintf(id, sizeof(id), "%s", s->id);
    }
    pthread_mutex_unlock(&f->mu);
    if (!s) return "permission";
    const char *path = gd_share_str(tr_jv_get(request, "path"));
    if (!path || !gd_share_path_ok(path, strlen(path))) return "name";
    const bool transfer = !strcmp(t, "get") || !strcmp(t, "put");
    if (transfer && l->r) return "busy"; /* one at a time */
    int root = gd_share_open_root(folder);
    if (root < 0) return "missing";
    const char *why = NULL;
    char name[GD_SHARE_NAME_BYTES];
    if (!strcmp(t, "list")) {
        why = list(f, l, id, root, path, request, r);
    } else if (!strcmp(t, "get")) {
        why = start_get(f, l, id, root, path, r);
    } else if (!strcmp(t, "play")) {
        why = play(f, l, id, root, path, r);
    } else if (!strcmp(t, "put")) {
        why = start_put(l, root, path, request, r, replace);
    } else if (!strcmp(t, "mkdir")) {
        if (!(why = gd_share_mkdir(root, path, name))) reply_ok(l->ch, r, name);
    } else if (!strcmp(t, "rename")) {
        const char *to = gd_share_str(tr_jv_get(request, "to"));
        why = to && to[0] && gd_share_path_ok(to, strlen(to)) ? gd_share_rename(root, path, to) : "name";
        if (!why) reply_ok(l->ch, r, NULL);
    } else {
        deletion_t d = {.f = f, .l = l, .id = id};
        why = gd_share_delete(root, path, tr_jv_bool(tr_jv_get(request, "recursive"), false), delete_stops, &d);
        if (!why) reply_ok(l->ch, r, NULL);
    }
    if (l->r == r) snprintf(l->share, sizeof(l->share), "%s", id); /* of the transfer it began */
    close(root);
    return why;
}

void gd_share_from_visitor(gd_folder_t *f, link_t *l, uint8_t kind, const uint8_t *data, size_t len,
                           const tr_jv_t *root) {
    if (kind == DATA) {
        if (!l->r || !l->upload) return; /* left over from an upload that was refused */
        const char *why = may_still(f, l) ? gd_share_put_write(&l->put, data, len) : "permission";
        if (why) fail(l, why);
        else if (len) l->moved_ms = gd_share_now_ms();
        return;
    }
    const char *t = gd_share_str(tr_jv_get(root, "t"));
    const tr_jv_t *rv = tr_jv_get(root, "r");
    const int64_t r = tr_jv_i64(rv, 0);
    if (!t || !tr_jv_is_int(rv) || r < 1 || r > R_MAX) return;
    if (!strcmp(t, "cancel")) {
        if (l->r == r) gd_share_drop(l);
    } else if (!strcmp(t, "end")) {
        if (l->r != r || !l->upload) return;
        char name[GD_SHARE_NAME_BYTES];
        const char *why = may_still(f, l) ? gd_share_put_finish(&l->put, name) : "permission";
        if (why) fail(l, why);
        else {
            reply_ok(l->ch, r, name);
            gd_share_drop(l);
        }
    } else if (!strcmp(t, "list") || !strcmp(t, "get") || !strcmp(t, "put") || !strcmp(t, "mkdir") ||
               !strcmp(t, "rename") || !strcmp(t, "delete") || !strcmp(t, "play")) {
        const char *why = serve(f, l, t, root, r);
        if (why) reply_no(l->ch, r, why);
    }
}

void gd_share_offer_json(gd_folder_t *f, const char *device, const char *t, tr_jb_t *jb) {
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
    gd_share_offer_json(f, l->device, "shares", &jb);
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

bool gd_share_link_tick(gd_folder_t *f, link_t *l) {
    tell(f, l);
    if (pthread_mutex_trylock(&l->io) != 0) return false; /* at its disk work: the next round */
    if (!l->r) {
        pthread_mutex_unlock(&l->io);
        return false;
    }
    const bool allowed = still(f, l);
    pthread_mutex_unlock(&f->mu);
    bool sending = false;
    if (!allowed) {
        fail(l, "permission");
    } else {
        const uint64_t now = gd_share_now_ms(), before = l->out.done;
        const char *why = gd_share_flow(l->ch, &l->out, l->r);
        if (l->out.done != before) l->moved_ms = now;
        if (why || (now > l->moved_ms && now - l->moved_ms >= IDLE_MS)) fail(l, why ? why : "storage");
        else if (l->out.ended) gd_share_drop(l);
        else sending = l->out.fd >= 0;
    }
    pthread_mutex_unlock(&l->io);
    pthread_mutex_lock(&f->mu);
    return sending;
}
