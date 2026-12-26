/* sync.json, and the messages about the person in JSON. */

#include "gd_sync_internal.h"

#include "tr_settings.h"

#include <errno.h>
#include <fcntl.h>
#include <openssl/crypto.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FILE_ROOM 32768 /* 64 devices take less than 6 KiB */

bool gd_sync_epoch_ok(const char *epoch) {
    return strlen(epoch) == 16 && strspn(epoch, "0123456789abcdef") == 16;
}

static size_t find(const gd_sync_store_t *st, const char *id) {
    size_t i = 0;
    while (i < st->count && strcmp(st->list[i].id, id) != 0) ++i;
    return i;
}

void gd_sync_store_load(gd_sync_store_t *st, const char *dir, const char *own_epoch) {
    memset(st, 0, sizeof(*st));
    snprintf(st->path, sizeof(st->path), "%s/sync.json", dir);
    snprintf(st->own, sizeof(st->own), "%s", own_epoch);
    int fd = open(st->path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return;
    static const size_t room = FILE_ROOM;
    char *buf = malloc(room);
    size_t len = 0;
    while (buf && len < room) {
        ssize_t n = read(fd, buf + len, room - len);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) break;
        len += (size_t)n;
    }
    close(fd);
    tr_jv_t *root = buf ? tr_json_parse(buf, len) : NULL;
    free(buf);
    const tr_jv_t *devices = tr_jv_get(root, "devices");
    bool ours = tr_jv_i64(tr_jv_get(root, "v"), 0) == 1 && tr_jv_is_obj(devices) &&
                strcmp(tr_jv_str(tr_jv_get(root, "own"), ""), st->own) == 0;
    for (size_t i = 0; ours && i < devices->u.obj.count && st->count < TR_NEARBY_PAIRED_MAX; ++i) {
        const char *id = devices->u.obj.pairs[i].key;
        const tr_jv_t *v = devices->u.obj.pairs[i].val;
        const char *epoch = tr_jv_str(tr_jv_get(v, "epoch"), "");
        int64_t since = tr_jv_i64(tr_jv_get(v, "since"), -1);
        if (!tr_card_is_id(id) || !gd_sync_epoch_ok(epoch) || since < 0 || find(st, id) < st->count) continue;
        gd_sync_have_t *h = &st->list[st->count++];
        snprintf(h->id, sizeof(h->id), "%s", id);
        memcpy(h->epoch, epoch, sizeof(h->epoch));
        h->since = (uint64_t)since;
    }
    tr_json_free(root);
}

uint64_t gd_sync_store_since(const gd_sync_store_t *st, const char *id, const char *epoch) {
    size_t i = find(st, id);
    return i < st->count && strcmp(st->list[i].epoch, epoch) == 0 ? st->list[i].since : 0;
}

bool gd_sync_store_note(gd_sync_store_t *st, const char *id, const char *epoch, uint64_t since) {
    size_t i = find(st, id);
    if (i < st->count && strcmp(st->list[i].epoch, epoch) == 0 && st->list[i].since >= since) return true;
    if (i == TR_NEARBY_PAIRED_MAX) { /* full: the one noted first goes, and is asked for all again */
        memmove(st->list, st->list + 1, (--st->count) * sizeof(st->list[0]));
        i = st->count;
    }
    if (i == st->count) st->count++;
    gd_sync_have_t *h = &st->list[i];
    snprintf(h->id, sizeof(h->id), "%s", id);
    snprintf(h->epoch, sizeof(h->epoch), "%s", epoch);
    h->since = since;
    tr_jb_t jb;
    tr_jb_init(&jb, 512);
    tr_jb_obj_begin(&jb);
    tr_jb_kv_int(&jb, "v", 1);
    tr_jb_kv_str(&jb, "own", st->own);
    tr_jb_kv_obj_begin(&jb, "devices");
    for (size_t k = 0; k < st->count; ++k) {
        tr_jb_kv_obj_begin(&jb, st->list[k].id);
        tr_jb_kv_str(&jb, "epoch", st->list[k].epoch);
        tr_jb_kv_uint(&jb, "since", st->list[k].since);
        tr_jb_obj_end(&jb);
    }
    tr_jb_obj_end(&jb);
    tr_jb_obj_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    bool ok = json && tr_settings_write_atomic_0600(st->path, json, len);
    free(json);
    return ok;
}

/* ---- the person ---- */

char *gd_sync_person_json(const char *type, const tr_person_share_t *p, bool secret, size_t *len) {
    tr_jb_t jb;
    tr_jb_init(&jb, 16384); /* more than the largest: growing would leave copies of the secret behind */
    tr_jb_obj_begin(&jb);
    tr_jb_kv_str(&jb, "t", type);
    if (secret) {
        tr_jb_kv_str(&jb, "secret", p->secret);
        tr_jb_kv_int(&jb, "since", p->since);
        tr_jb_kv_uint(&jb, "gen", p->gen);
    }
    tr_card_was_json(&jb, p->was, p->was_count);
    tr_jb_kv_arr_begin(&jb, "dropped");
    for (size_t i = 0; i < p->dropped_count; ++i) {
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "id", p->dropped[i].id);
        tr_jb_kv_uint(&jb, "n", p->dropped[i].n);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    tr_jb_kv_arr_begin(&jb, "devices");
    for (size_t i = 0; i < p->count; ++i) tr_jb_str(&jb, p->devices[i]);
    tr_jb_arr_end(&jb);
    tr_jb_obj_end(&jb);
    return tr_jb_take(&jb, len);
}

static bool take(const tr_jv_t *v, char *out, size_t cap) {
    if (!tr_jv_is_str(v) || v->u.str.len >= cap || strlen(v->u.str.s) != v->u.str.len) return false;
    memcpy(out, v->u.str.s, v->u.str.len + 1);
    return true;
}

bool gd_sync_person_parse(const tr_jv_t *root, tr_person_share_t *out) {
    memset(out, 0, sizeof(*out));
    const tr_jv_t *secret = tr_jv_get(root, "secret"), *was = tr_jv_get(root, "was"),
                  *dropped = tr_jv_get(root, "dropped"), *devices = tr_jv_get(root, "devices");
    bool ok = tr_jv_is_arr(was) && tr_jv_len(was) <= TR_PERSON_WAS_MAX && tr_jv_is_arr(dropped) &&
              tr_jv_len(dropped) <= TR_PERSON_DROPPED_MAX && tr_jv_is_arr(devices) &&
              tr_jv_len(devices) <= TR_PERSON_DEVICES_MAX;
    if (secret) {
        int64_t gen = tr_jv_i64(tr_jv_get(root, "gen"), -1);
        out->since = tr_jv_i64(tr_jv_get(root, "since"), -1);
        ok = ok && take(secret, out->secret, sizeof(out->secret)) && gen >= 0 && gen <= TR_PERSON_GEN_MAX;
        if (ok) out->gen = (uint32_t)gen;
        if (tr_jv_is_str(secret)) OPENSSL_cleanse(secret->u.str.s, secret->u.str.len);
    }
    for (size_t i = 0; ok && i < tr_jv_len(was); ++i) {
        const tr_jv_t *v = tr_jv_at(was, i);
        tr_person_was_t *w = &out->was[out->was_count++];
        ok = take(tr_jv_get(v, "key"), w->key, sizeof(w->key)) && take(tr_jv_get(v, "to"), w->to, sizeof(w->to)) &&
             take(tr_jv_get(v, "sig"), w->sig, sizeof(w->sig));
    }
    for (size_t i = 0; ok && i < tr_jv_len(dropped); ++i) {
        const tr_jv_t *v = tr_jv_at(dropped, i);
        int64_t n = tr_jv_i64(tr_jv_get(v, "n"), 0);
        tr_person_drop_t *d = &out->dropped[out->dropped_count++];
        ok = take(tr_jv_get(v, "id"), d->id, sizeof(d->id)) && n >= 1 && n <= TR_PERSON_GEN_MAX;
        if (ok) d->n = (uint32_t)n;
    }
    for (size_t i = 0; ok && i < tr_jv_len(devices); ++i) {
        ok = take(tr_jv_at(devices, i), out->devices[out->count++], sizeof(out->devices[0]));
    }
    if (!ok) OPENSSL_cleanse(out, sizeof(*out));
    return ok;
}
