#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include "tr_settings.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

struct tr_nearby_friends {
    pthread_mutex_t mu;
    char path[PATH_MAX];
    bool unread; /* a file is there but could not be read or set aside: never replace it */
    size_t count;
    tr_nearby_friend_t list[TR_NEARBY_FRIENDS_MAX];
};

static size_t find(const tr_nearby_friends_t *f, const char *id) {
    size_t i = 0;
    while (i < f->count && (!id || strcmp(f->list[i].id, id) != 0)) ++i;
    return i;
}

static bool copy_text(const tr_jv_t *v, char *out, size_t cap) {
    if (!tr_jv_is_str(v) || v->u.str.len >= cap || strlen(v->u.str.s) != v->u.str.len) return false;
    memcpy(out, v->u.str.s, v->u.str.len + 1);
    return true;
}

static bool valid(const tr_nearby_friend_t *d) {
    char code[TR_NEARBY_CODE_LEN + 1], user[TR_NEARBY_USER_CAP];
    return tr_nearby_code(d->id, code) && d->name[0] && d->since >= 0 &&
           (strcmp(d->type, "desktop") == 0 || strcmp(d->type, "phone") == 0) &&
           (!d->user[0] || (tr_nearby_user_clean(d->user, user) && strcmp(user, d->user) == 0));
}

/* False when one entry is wrong: nothing in the file can be believed then. */
static bool parse(const tr_jv_t *root, tr_nearby_friends_t *f) {
    const tr_jv_t *list = tr_jv_get(root, "friends");
    if (tr_jv_i64(tr_jv_get(root, "v"), 0) != 1 || !tr_jv_is_arr(list) || tr_jv_len(list) > TR_NEARBY_FRIENDS_MAX) {
        return false;
    }
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        const tr_jv_t *v = tr_jv_at(list, i), *remote = tr_jv_get(v, "remote");
        tr_nearby_friend_t d = {.since = tr_jv_i64(tr_jv_get(v, "since"), -1), .remote = tr_jv_bool(remote, false)};
        if (!tr_jv_is_bool(remote) || !copy_text(tr_jv_get(v, "id"), d.id, sizeof(d.id)) ||
            !copy_text(tr_jv_get(v, "name"), d.name, sizeof(d.name)) ||
            !copy_text(tr_jv_get(v, "user"), d.user, sizeof(d.user)) ||
            !copy_text(tr_jv_get(v, "type"), d.type, sizeof(d.type)) || !valid(&d) || find(f, d.id) < f->count) {
            return false;
        }
        f->list[f->count++] = d;
    }
    return true;
}

/* With the lock held: `next` replaces the list once it is on disk. */
static bool commit(tr_nearby_friends_t *f, const tr_nearby_friend_t *next, size_t count) {
    if (f->unread) return false;
    tr_jb_t jb;
    tr_jb_init(&jb, 256);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_arr_begin(&jb, "friends");
    for (size_t i = 0; i < count; ++i) {
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", next[i].id);
        tr_jb_kv_str(&jb, "name", next[i].name);
        tr_jb_kv_str(&jb, "user", next[i].user);
        tr_jb_kv_str(&jb, "type", next[i].type);
        tr_jb_kv_int(&jb, "since", next[i].since);
        tr_jb_kv_bool(&jb, "remote", next[i].remote);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    bool ok = json && tr_settings_write_atomic_0600(f->path, json, len);
    free(json);
    if (ok) {
        memcpy(f->list, next, count * sizeof(*next));
        f->count = count;
    }
    return ok;
}

tr_nearby_friends_t *tr_nearby_friends_open(const char *dir) {
    tr_nearby_friends_t *f = dir && dir[0] ? calloc(1, sizeof(*f)) : NULL;
    if (!f) return NULL;
    int len = snprintf(f->path, sizeof(f->path), "%s/nearby-friends.json", dir);
    if (len < 0 || (size_t)len >= sizeof(f->path) || pthread_mutex_init(&f->mu, NULL) != 0) {
        free(f);
        return NULL;
    }
    tr_jv_t *root = NULL;
    tr_nearby_file_result_t res = tr_nearby_file_read(f->path, &root);
    if (res == TR_NEARBY_FILE_OK && !parse(root, f)) res = TR_NEARBY_FILE_DAMAGED;
    tr_json_free(root);
    if (res != TR_NEARBY_FILE_OK && res != TR_NEARBY_FILE_MISSING) {
        char aside[PATH_MAX + 16];
        snprintf(aside, sizeof(aside), "%s.damaged", f->path);
        f->count = 0;
        f->unread = !(res == TR_NEARBY_FILE_DAMAGED && rename(f->path, aside) == 0);
        fprintf(stderr, "Nearby: %s could not be read, so there are no friends\n", f->path);
    }
    return f;
}

void tr_nearby_friends_close(tr_nearby_friends_t *f) {
    if (!f) return;
    pthread_mutex_destroy(&f->mu);
    free(f);
}

bool tr_nearby_friends_add(tr_nearby_friends_t *f, const tr_nearby_friend_t *who) {
    if (!f || !valid(who)) return false;
    tr_nearby_friend_t next[TR_NEARBY_FRIENDS_MAX];
    pthread_mutex_lock(&f->mu);
    size_t i = find(f, who->id), count = f->count;
    bool ok = i < TR_NEARBY_FRIENDS_MAX;
    if (ok) {
        memcpy(next, f->list, count * sizeof(*next));
        next[i] = *who;
        if (i < count) { /* kept: since when, and what the owner allowed */
            next[i].since = f->list[i].since;
            next[i].remote = f->list[i].remote;
        } else {
            count++;
        }
        ok = commit(f, next, count);
    }
    pthread_mutex_unlock(&f->mu);
    return ok;
}

bool tr_nearby_friends_remove(tr_nearby_friends_t *f, const char *id) {
    if (!f) return false;
    tr_nearby_friend_t next[TR_NEARBY_FRIENDS_MAX];
    pthread_mutex_lock(&f->mu);
    size_t i = find(f, id);
    bool ok = i < f->count;
    if (ok) {
        memcpy(next, f->list, i * sizeof(*next));
        memcpy(next + i, f->list + i + 1, (f->count - i - 1) * sizeof(*next));
        ok = commit(f, next, f->count - 1);
    }
    pthread_mutex_unlock(&f->mu);
    return ok;
}

bool tr_nearby_friends_set_remote(tr_nearby_friends_t *f, const char *id, bool remote) {
    if (!f) return false;
    tr_nearby_friend_t next[TR_NEARBY_FRIENDS_MAX];
    pthread_mutex_lock(&f->mu);
    size_t i = find(f, id);
    bool ok = i < f->count;
    if (ok) {
        memcpy(next, f->list, f->count * sizeof(*next));
        next[i].remote = remote;
        ok = commit(f, next, f->count);
    }
    pthread_mutex_unlock(&f->mu);
    return ok;
}

bool tr_nearby_friends_find(tr_nearby_friends_t *f, const char *id, tr_nearby_friend_t *out) {
    if (!f) return false;
    pthread_mutex_lock(&f->mu);
    size_t i = find(f, id);
    bool ok = i < f->count;
    if (ok && out) *out = f->list[i];
    pthread_mutex_unlock(&f->mu);
    return ok;
}

size_t tr_nearby_friends_list(tr_nearby_friends_t *f, tr_nearby_friend_t out[TR_NEARBY_FRIENDS_MAX]) {
    if (!f) return 0;
    pthread_mutex_lock(&f->mu);
    size_t count = f->count;
    memcpy(out, f->list, count * sizeof(*out));
    pthread_mutex_unlock(&f->mu);
    return count;
}

/* ---- the service ---- */

tr_nearby_friends_t *tr_nearby_friends_of(tr_nearby_t *n) { return n->friends; }

bool tr_nearby_is_friend(tr_nearby_t *n, const char *id) { return tr_nearby_friends_find(n->friends, id, NULL); }

static bool removed(tr_nearby_t *n, const char *id) { return n->trust && tr_nearby_trust_removed(n->trust, id); }

static bool no_room(tr_nearby_t *n, const char *id) {
    tr_nearby_friend_t list[TR_NEARBY_FRIENDS_MAX];
    return !tr_nearby_is_friend(n, id) && tr_nearby_friends_list(n->friends, list) >= TR_NEARBY_FRIENDS_MAX;
}

void tr_nearby_friends_prune(tr_nearby_t *n) {
    tr_nearby_friend_t list[TR_NEARBY_FRIENDS_MAX];
    size_t count = tr_nearby_friends_list(n->friends, list);
    for (size_t i = 0; i < count; ++i) {
        if (tr_nearby_trusts(n, list[i].id) || removed(n, list[i].id)) {
            (void)tr_nearby_friends_remove(n->friends, list[i].id);
        }
    }
}

static const char *op_of(const tr_nearby_service_ask_t *ask) { return tr_jv_str(tr_jv_get(ask->args, "op"), ""); }

static tr_nearby_verdict_t judge(void *user, const tr_nearby_service_ask_t *ask, const char **reason, char **answer) {
    tr_nearby_t *n = user;
    (void)answer;
    bool end = strcmp(op_of(ask), "end") == 0;
    if (ask->relation == TR_NEARBY_OWN || (!end && strcmp(op_of(ask), "ask") != 0)) *reason = "invalid";
    else if (end) return TR_NEARBY_LET_IN; /* giving something up needs no yes */
    else if (!n->friends) *reason = "unavailable";
    else if (removed(n, ask->id)) *reason = "unpaired";
    else if (no_room(n, ask->id)) *reason = "full";
    else return ask->relation == TR_NEARBY_FRIEND ? TR_NEARBY_LET_IN : TR_NEARBY_ASK_OWNER;
    return TR_NEARBY_TURN_AWAY;
}

/* Accepted, on either side: there is nothing to say afterwards. */
static void on_open(void *user, tr_nearby_channel_t *c, const tr_nearby_service_ask_t *ask, const tr_jv_t *answer) {
    tr_nearby_t *n = user;
    (void)answer;
    if (strcmp(op_of(ask), "ask") == 0) {
        tr_nearby_friend_t d = {.since = (int64_t)time(NULL)};
        memcpy(d.id, ask->id, sizeof(d.id));
        snprintf(d.name, sizeof(d.name), "%s", ask->name[0] ? ask->name : "GhostDesk");
        (void)tr_nearby_user_clean(ask->user, d.user);
        snprintf(d.type, sizeof(d.type), "%s", strcmp(ask->type, "phone") == 0 ? "phone" : "desktop");
        bool saved = tr_nearby_friends_add(n->friends, &d);
        tr_nearby_channel_close(c, saved ? "ended" : "unavailable");
        tr_nearby_devices_changed(n);
        return;
    }
    tr_nearby_channel_close(c, "ended"); /* before dropping, which would name another reason */
    if (tr_nearby_channel_incoming(c) && tr_nearby_friends_remove(n->friends, ask->id)) {
        tr_nearby_channel_drop_device(n, tr_nearby_channel_device(c));
        tr_nearby_devices_changed(n);
    }
}

static void on_packet(void *user, tr_nearby_channel_t *c, uint8_t kind, const uint8_t *data, size_t len) {
    (void)user, (void)c, (void)kind, (void)data, (void)len;
}

static void on_close(void *user, tr_nearby_channel_t *c, const char *reason) { (void)user, (void)c, (void)reason; }

bool tr_nearby_friend_service_add(tr_nearby_t *n) {
    const tr_nearby_service_t service = {.name = "friend", .judge = judge, .on_open = on_open,
                                         .on_packet = on_packet, .on_close = on_close, .user = n};
    return tr_nearby_service_add(n, &service);
}

bool tr_nearby_friend_ask(tr_nearby_t *n, const char *device_id, char out_id[17], char *err, size_t err_cap) {
    const char *why = NULL;
    if (!n->friends) why = "Friends are not available.";
    else if (tr_nearby_trusts(n, device_id)) why = "That is already one of your devices.";
    else if (removed(n, device_id)) why = "You removed that device. Allow it again first.";
    else if (no_room(n, device_id)) why = "You already have 64 friends. Remove one and try again.";
    if (!why) return tr_nearby_channel_open(n, device_id, "friend", "{\"op\":\"ask\"}", NULL, out_id, err, err_cap);
    out_id[0] = '\0';
    if (err_cap) snprintf(err, err_cap, "%s", why);
    return false;
}

bool tr_nearby_friend_end(tr_nearby_t *n, const char *device_id) {
    if (!tr_nearby_friends_remove(n->friends, device_id)) return false;
    tr_nearby_channel_drop_device(n, device_id);
    tr_nearby_devices_changed(n);
    char id[17], err[96]; /* best effort: an unreachable device keeps us, and is a stranger here */
    (void)tr_nearby_channel_open(n, device_id, "friend", "{\"op\":\"end\"}", NULL, id, err, sizeof(err));
    return true;
}
