#define TR_NEARBY_FRIENDS_INTERNAL
#include "tr_nearby_friends.h"

#include "tr_nearby_account.h"
#include "tr_settings.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FRIENDS_FILE_MAX (1u << 20) /* 128 entries with the largest cards need about half */

static const char *const k_lists[] = {"friends", "asked", "asks"};

static bool copy_text(const tr_jv_t *v, char *out, size_t cap) {
    if (!tr_jv_is_str(v) || v->u.str.len >= cap || strlen(v->u.str.s) != v->u.str.len) return false;
    memcpy(out, v->u.str.s, v->u.str.len + 1);
    return true;
}

static bool id_or_empty(const char *id) {
    char code[TR_NEARBY_CODE_LEN + 1];
    return !id[0] || tr_nearby_code(id, code);
}

static void write_entry(tr_jb_t *jb, const tr_nearby_friend_t *e, tr_nearby_friend_list_t of) {
    tr_jb_kv_str(jb, "person", e->person);
    tr_jb_key(jb, "card");
    if (e->card) tr_card_json(jb, e->card);
    else tr_jb_null(jb);
    tr_jb_kv_str(jb, "id", e->id);
    tr_jb_kv_str(jb, "name", e->name);
    tr_jb_kv_str(jb, "user", e->user);
    tr_jb_kv_str(jb, "type", e->type);
    tr_jb_kv_int(jb, of == TR_NEARBY_FRIENDS ? "since" : "at", e->since);
    if (of == TR_NEARBY_FRIENDS) tr_jb_kv_bool(jb, "remote", e->remote);
    tr_jb_kv_int(jb, "ver", e->ver);
    tr_jb_kv_str(jb, "dev", e->dev);
    tr_jb_kv_bool(jb, "gone", e->gone);
}

/* Version 1 has only id, name, user, type, since and remote. The card is the caller's to free. */
static bool read_entry(const tr_jv_t *v, tr_nearby_friend_list_t of, int version, tr_nearby_friend_t *e) {
    const tr_jv_t *remote = tr_jv_get(v, "remote"), *card = tr_jv_get(v, "card");
    *e = (tr_nearby_friend_t){.since = tr_jv_i64(tr_jv_get(v, of == TR_NEARBY_FRIENDS ? "since" : "at"), -1),
                              .remote = tr_jv_bool(remote, false)};
    if ((of == TR_NEARBY_FRIENDS && !tr_jv_is_bool(remote)) || !copy_text(tr_jv_get(v, "id"), e->id, sizeof(e->id)) ||
        !copy_text(tr_jv_get(v, "name"), e->name, sizeof(e->name)) ||
        !copy_text(tr_jv_get(v, "user"), e->user, sizeof(e->user)) ||
        !copy_text(tr_jv_get(v, "type"), e->type, sizeof(e->type)) || !tr_friends_valid(e)) {
        return false;
    }
    if (version == 1) return true;
    e->ver = tr_jv_i64(tr_jv_get(v, "ver"), -1);
    e->gone = tr_jv_bool(tr_jv_get(v, "gone"), false);
    if (e->ver < 0 || !tr_jv_is_bool(tr_jv_get(v, "gone")) ||
        !copy_text(tr_jv_get(v, "dev"), e->dev, sizeof(e->dev)) || !id_or_empty(e->dev) ||
        !copy_text(tr_jv_get(v, "person"), e->person, sizeof(e->person)) || !id_or_empty(e->person)) {
        return false;
    }
    if (tr_jv_is_obj(card)) {
        e->card = malloc(sizeof(*e->card));
        if (!e->card || !tr_card_parse(card, e->card)) {
            free(e->card);
            e->card = NULL;
            return false;
        }
        memcpy(e->person, e->card->id, sizeof(e->person));
    }
    return true;
}

/* False when one entry is wrong: nothing in the file can be believed then. */
static bool parse(const tr_jv_t *root, tr_nearby_friends_t *f) {
    const int64_t version = tr_jv_i64(tr_jv_get(root, "v"), 0);
    if (version != 1 && version != 2) return false;
    tr_friends_data_t *d = f->data;
    for (int of = 0; of < (version == 1 ? 1 : 3); ++of) {
        const tr_jv_t *list = tr_jv_get(root, k_lists[of]);
        if (!tr_jv_is_arr(list) || tr_jv_len(list) > TR_FRIENDS_SLOTS) return false;
        for (size_t i = 0; i < tr_jv_len(list); ++i) {
            tr_nearby_friend_t *e = &d->list[of][d->count[of]];
            if (!read_entry(tr_jv_at(list, i), of, (int)version, e)) return false;
            for (size_t k = 0; version == 1 && k < d->count[of]; ++k) {
                if (strcmp(d->list[of][k].id, e->id) == 0) return false;
            }
            d->count[of]++;
        }
    }
    const tr_jv_t *tells = tr_jv_get(root, "tell");
    for (size_t i = 0; i < tr_jv_len(tells) && d->tell_count < TR_NEARBY_TELLS_MAX; ++i) {
        const tr_jv_t *v = tr_jv_at(tells, i);
        tr_nearby_tell_t *t = &d->tells[d->tell_count];
        *t = (tr_nearby_tell_t){.at = tr_jv_i64(tr_jv_get(v, "at"), 0)};
        if (copy_text(tr_jv_get(v, "op"), t->op, sizeof(t->op)) && copy_text(tr_jv_get(v, "id"), t->id, sizeof(t->id)) &&
            copy_text(tr_jv_get(v, "person"), t->person, sizeof(t->person))) {
            d->tell_count++;
        }
    }
    f->old = version == 1;
    return true;
}

/* The whole file, or NULL; `missing` and `damaged` say why. */
static char *slurp(const char *path, size_t *len, bool *missing, bool *damaged) {
    *len = 0;
    *missing = *damaged = false;
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        *missing = errno == ENOENT;
        *damaged = errno == ELOOP || errno == ENXIO || errno == EACCES;
        return NULL;
    }
    struct stat st;
    char *buf = malloc(FRIENDS_FILE_MAX);
    bool ok = buf && fstat(fd, &st) == 0;
    if (ok && (!S_ISREG(st.st_mode) || st.st_uid != geteuid())) ok = false, *damaged = true;
    if (ok && (st.st_mode & 077) != 0) ok = fchmod(fd, 0600) == 0;
    while (ok && *len < FRIENDS_FILE_MAX) {
        ssize_t n = read(fd, buf + *len, FRIENDS_FILE_MAX - *len);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) ok = false;
        if (n <= 0) break;
        *len += (size_t)n;
    }
    close(fd);
    if (ok && *len == FRIENDS_FILE_MAX) ok = false, *damaged = true;
    if (ok) return buf;
    free(buf);
    return NULL;
}

/* Once, before version 2 takes the place of version 1: what an older Lightsout can read. */
static bool keep_old(tr_nearby_friends_t *f) {
    char copy[PATH_MAX + 8];
    snprintf(copy, sizeof(copy), "%s.v1", f->path);
    size_t len = 0;
    bool missing = false, damaged = false;
    char *text = access(copy, F_OK) == 0 ? NULL : slurp(f->path, &len, &missing, &damaged);
    const bool ok = access(copy, F_OK) == 0 || (text && tr_settings_write_atomic_0600(copy, text, len));
    free(text);
    if (ok) f->old = false;
    return ok;
}

bool tr_friends_save(tr_nearby_friends_t *f, const tr_friends_data_t *d) {
    if (f->old && !keep_old(f)) return false;
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 2);
    for (int of = 0; of < 3; ++of) {
        tr_jb_kv_arr_begin(&jb, k_lists[of]);
        for (size_t i = 0; i < d->count[of]; ++i) {
            tr_jb_obj_begin(&jb);
            write_entry(&jb, &d->list[of][i], of);
            tr_jb_obj_end(&jb);
        }
        tr_jb_arr_end(&jb);
    }
    tr_jb_kv_arr_begin(&jb, "tell");
    for (size_t i = 0; i < d->tell_count; ++i) {
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "op", d->tells[i].op);
        tr_jb_kv_str(&jb, "id", d->tells[i].id);
        tr_jb_kv_str(&jb, "person", d->tells[i].person);
        tr_jb_kv_int(&jb, "at", d->tells[i].at);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    bool ok = json && len < FRIENDS_FILE_MAX && tr_settings_write_atomic_0600(f->path, json, len);
    free(json);
    return ok;
}

tr_nearby_friends_t *tr_nearby_friends_open(const char *dir) {
    tr_nearby_friends_t *f = dir && dir[0] ? calloc(1, sizeof(*f)) : NULL;
    if (!f) return NULL;
    int n = snprintf(f->path, sizeof(f->path), "%s/nearby-friends.json", dir);
    f->data = calloc(1, sizeof(*f->data));
    if (!f->data || n < 0 || (size_t)n >= sizeof(f->path) || pthread_mutex_init(&f->mu, NULL) != 0) {
        free(f->data);
        free(f);
        return NULL;
    }
    size_t len = 0;
    bool missing = false, damaged = false;
    char *text = slurp(f->path, &len, &missing, &damaged);
    bool ok = text != NULL;
    if (text) {
        tr_jv_t *root = tr_json_parse(text, len);
        ok = root && parse(root, f);
        damaged = !ok;
        tr_json_free(root);
        free(text);
    }
    if (!ok && !missing) {
        char aside[PATH_MAX + 16];
        snprintf(aside, sizeof(aside), "%s.damaged", f->path);
        tr_friends_data_t *empty = calloc(1, sizeof(*empty));
        if (empty) tr_friends_drop(f->data), f->data = empty;
        f->old = false;
        f->unread = !(empty && damaged && rename(f->path, aside) == 0);
        fprintf(stderr, "Nearby: %s could not be read, so there are no friends\n", f->path);
    }
    return f;
}

void tr_nearby_friends_close(tr_nearby_friends_t *f) {
    if (!f) return;
    tr_friends_drop(f->data);
    pthread_mutex_destroy(&f->mu);
    free(f);
}

/* ---- between own devices ---- */

bool tr_nearby_friends_records(tr_nearby_friends_t *f, tr_jb_t *jb, size_t *from, size_t room) {
    if (!f) return false;
    pthread_mutex_lock(&f->mu);
    const tr_friends_data_t *d = f->data;
    size_t k = 0;
    bool left = false;
    for (int of = 0; !left && of < 3; ++of) {
        for (size_t i = 0; !left && i < d->count[of]; ++i, ++k) {
            if (k < *from) continue;
            if (jb->len >= room) {
                left = true;
                break;
            }
            tr_jb_obj_begin(jb);
            tr_jb_kv_str(jb, "r", of == TR_NEARBY_FRIENDS ? "f" : "q");
            if (of != TR_NEARBY_FRIENDS) tr_jb_kv_str(jb, "of", k_lists[of]);
            write_entry(jb, &d->list[of][i], of);
            tr_jb_obj_end(jb);
            *from = k + 1;
        }
    }
    pthread_mutex_unlock(&f->mu);
    return left;
}

static bool newer(const tr_nearby_friend_t *a, const tr_nearby_friend_t *b) {
    return a->ver > b->ver || (a->ver == b->ver && strcmp(a->dev, b->dev) > 0);
}

/* One record into `next`; takes over its card. */
static bool take(tr_nearby_friends_t *f, tr_friends_data_t *next, tr_nearby_friend_list_t of, tr_nearby_friend_t *in) {
    bool drop[TR_FRIENDS_SLOTS] = {false}, wins = true, changed = false, remote = false;
    size_t live = 0;
    for (size_t i = 0; i < next->count[of]; ++i) {
        tr_nearby_friend_t *old = &next->list[of][i];
        live += tr_friends_live(old, of);
        if (!tr_friends_same(old, in)) continue;
        drop[i] = true;
        if (old->carded > in->carded) in->carded = old->carded;
        wins = wins && newer(in, old);
        /* What may control this computer is for its own owner to say. */
        remote = remote || (!old->gone && old->remote);
    }
    for (size_t i = 0; i < next->count[of]; ++i) { /* the card follows the newer card */
        tr_nearby_friend_t *old = &next->list[of][i];
        if (!drop[i] || !old->card || !in->card) continue;
        if (wins && tr_card_replaces(old->card, in->card)) {
            *in->card = *old->card;
            memcpy(in->person, in->card->id, sizeof(in->person));
        } else if (!wins && !old->gone && tr_card_replaces(in->card, old->card)) {
            *old->card = *in->card;
            memcpy(old->person, old->card->id, sizeof(old->person));
            changed = true;
        }
    }
    for (size_t i = 0; wins && of != TR_NEARBY_FRIENDS && !in->gone && i < next->count[0]; ++i) {
        wins = next->list[0][i].gone || !tr_friends_same(&next->list[0][i], in);
    }
    if (of == TR_NEARBY_FRIENDS && !in->gone && live >= TR_NEARBY_FRIENDS_MAX) {
        bool known = false;
        for (size_t i = 0; i < next->count[of]; ++i) known = known || (drop[i] && !next->list[of][i].gone);
        wins = wins && known;
    }
    if (!wins) {
        free(in->card);
        in->card = NULL;
        return changed;
    }
    in->remote = !in->gone && remote;
    const tr_nearby_friend_t who = *in; /* its card moves into the list */
    if (!tr_friends_place(next, of, drop, in)) return changed;
    if (of == TR_NEARBY_FRIENDS && !who.gone) tr_friends_end_requests(f, next, &who);
    return true;
}

bool tr_nearby_friends_merge(tr_nearby_friends_t *f, const tr_jv_t *list) {
    if (!f || !tr_jv_is_arr(list)) return false;
    pthread_mutex_lock(&f->mu);
    tr_friends_data_t *next = tr_friends_clone(f->data);
    bool changed = false;
    for (size_t i = 0; next && i < tr_jv_len(list); ++i) {
        const tr_jv_t *v = tr_jv_at(list, i);
        const char *r = tr_jv_str(tr_jv_get(v, "r"), ""), *which = tr_jv_str(tr_jv_get(v, "of"), "");
        const int of = !strcmp(r, "f") ? TR_NEARBY_FRIENDS : strcmp(r, "q") ? -1
                       : !strcmp(which, "asked") ? TR_NEARBY_ASKED : !strcmp(which, "asks") ? TR_NEARBY_ASKS : -1;
        tr_nearby_friend_t in;
        if (of < 0 || !read_entry(v, of, 2, &in)) continue;
        changed = take(f, next, of, &in) || changed;
    }
    if (changed) changed = tr_friends_commit(f, next, true);
    else tr_friends_drop(next);
    tr_friends_unlock(f, changed);
    return changed;
}
