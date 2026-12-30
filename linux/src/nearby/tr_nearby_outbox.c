#include "tr_nearby_outbox.h"

#include "tr_json.h"
#include "tr_nearby_wire.h"
#include "tr_settings.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define FILE_MAX (8L << 20)
#define PAUSED_MS 60000

typedef struct {
    bool used;
    tr_nearby_out_t e;
    tr_nearby_source_t *files;
    int64_t at_ms; /* CLOCK_REALTIME, of the last progress */
} item_t;

struct tr_nearby_outbox {
    char path[1024];
    pthread_mutex_t mu;
    item_t items[TR_NEARBY_OUTBOX_MAX];
};

static int64_t clock_ms(clockid_t id) {
    struct timespec ts;
    clock_gettime(id, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void tr_nearby_sources_free(tr_nearby_source_t *files, size_t count) {
    for (size_t i = 0; files && i < count; ++i) free(files[i].path);
    free(files);
}

static tr_nearby_source_t *copy_files(const tr_nearby_source_t *files, size_t count) {
    tr_nearby_source_t *out = calloc(count, sizeof(*out));
    for (size_t i = 0; out && i < count; ++i) {
        out[i] = files[i];
        if ((out[i].path = strdup(files[i].path))) continue;
        tr_nearby_sources_free(out, count);
        return NULL;
    }
    return out;
}

static void clear(item_t *it) {
    tr_nearby_sources_free(it->files, it->e.count);
    memset(it, 0, sizeof(*it));
}

bool tr_nearby_source_same(const tr_nearby_source_t *s, const struct stat *st) {
    return S_ISREG(st->st_mode) && (uint64_t)st->st_dev == s->dev && (uint64_t)st->st_ino == s->ino &&
           (uint64_t)st->st_size == s->size && (int64_t)st->st_mtim.tv_sec == s->mtime && (int64_t)st->st_mtim.tv_nsec == s->ns;
}

void tr_nearby_source_take(tr_nearby_source_t *s, const struct stat *st) {
    s->dev = (uint64_t)st->st_dev;
    s->ino = (uint64_t)st->st_ino;
    s->size = (uint64_t)st->st_size;
    s->mtime = (int64_t)st->st_mtim.tv_sec;
    s->ns = (int64_t)st->st_mtim.tv_nsec;
}

/* ---- the file ---- */

static void save(tr_nearby_outbox_t *o) {
    if (!o->path[0]) return;
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_arr_begin(&jb);
    for (size_t k = 0; k < TR_NEARBY_OUTBOX_MAX; ++k) {
        const item_t *it = &o->items[k];
        if (!it->used) continue;
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "tid", it->e.tid);
        tr_jb_kv_str(&jb, "id", it->e.id);
        tr_jb_kv_str(&jb, "peer", it->e.peer);
        tr_jb_kv_str(&jb, "name", it->e.peer_name);
        tr_jb_kv_str(&jb, "type", it->e.peer_type);
        tr_jb_kv_str(&jb, "by", it->e.by);
        tr_jb_kv_str(&jb, "why", it->e.why);
        tr_jb_kv_bool(&jb, "plain", it->e.plain);
        tr_jb_kv_bool(&jb, "over", it->e.over);
        tr_jb_kv_uint(&jb, "done", it->e.done);
        tr_jb_kv_int(&jb, "at_ms", it->at_ms);
        tr_jb_kv_arr_begin(&jb, "files");
        for (size_t f = 0; f < it->e.count; ++f) {
            const tr_nearby_source_t *s = &it->files[f];
            char ino[24], dev[24]; /* as text: a number of JSON may not hold them */
            snprintf(ino, sizeof(ino), "%llu", (unsigned long long)s->ino);
            snprintf(dev, sizeof(dev), "%llu", (unsigned long long)s->dev);
            tr_jb_obj_begin(&jb);
            tr_jb_kv_str(&jb, "path", s->path);
            tr_jb_kv_str(&jb, "dev", dev);
            tr_jb_kv_str(&jb, "ino", ino);
            tr_jb_kv_uint(&jb, "size", s->size);
            tr_jb_kv_int(&jb, "mtime", s->mtime);
            tr_jb_kv_int(&jb, "ns", s->ns);
            tr_jb_obj_end(&jb);
        }
        tr_jb_arr_end(&jb);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (json) (void)tr_settings_write_atomic_0600(o->path, json, len);
    free(json);
}

static void copy_of(char *out, size_t cap, const tr_jv_t *obj, const char *key) {
    snprintf(out, cap, "%s", tr_jv_str(tr_jv_get(obj, key), ""));
}

static bool load_one(item_t *it, const tr_jv_t *v) {
    const tr_jv_t *files = tr_jv_get(v, "files");
    const size_t count = tr_jv_is_arr(files) ? tr_jv_len(files) : 0;
    copy_of(it->e.tid, sizeof(it->e.tid), v, "tid");
    copy_of(it->e.id, sizeof(it->e.id), v, "id");
    copy_of(it->e.peer, sizeof(it->e.peer), v, "peer");
    if (strlen(it->e.tid) != 16 || strlen(it->e.id) != 16 || strlen(it->e.peer) != 32 || !count ||
        count > TR_NEARBY_FILES_MAX || !(it->files = calloc(count, sizeof(*it->files)))) {
        return false;
    }
    it->e.count = count;
    for (size_t f = 0; f < count; ++f) {
        const tr_jv_t *s = tr_jv_at(files, f);
        const char *path = tr_jv_str(tr_jv_get(s, "path"), "");
        if (path[0] != '/' || !(it->files[f].path = strdup(path))) return false;
        it->files[f].dev = strtoull(tr_jv_str(tr_jv_get(s, "dev"), ""), NULL, 10);
        it->files[f].ino = strtoull(tr_jv_str(tr_jv_get(s, "ino"), ""), NULL, 10);
        it->files[f].size = (uint64_t)tr_jv_i64(tr_jv_get(s, "size"), 0);
        it->files[f].mtime = tr_jv_i64(tr_jv_get(s, "mtime"), 0);
        it->files[f].ns = tr_jv_i64(tr_jv_get(s, "ns"), 0);
        it->e.total += it->files[f].size;
    }
    copy_of(it->e.peer_name, sizeof(it->e.peer_name), v, "name");
    copy_of(it->e.peer_type, sizeof(it->e.peer_type), v, "type");
    copy_of(it->e.by, sizeof(it->e.by), v, "by");
    copy_of(it->e.why, sizeof(it->e.why), v, "why");
    it->e.plain = tr_jv_bool(tr_jv_get(v, "plain"), false);
    it->e.over = tr_jv_bool(tr_jv_get(v, "over"), false);
    it->e.done = (uint64_t)tr_jv_i64(tr_jv_get(v, "done"), 0);
    if (it->e.plain && !it->e.over) { /* it ended with the program */
        it->e.over = true;
        snprintf(it->e.why, sizeof(it->e.why), "connection");
    }
    it->at_ms = tr_jv_i64(tr_jv_get(v, "at_ms"), 0);
    return it->used = clock_ms(CLOCK_REALTIME) - it->at_ms <= TR_NEARBY_OUTBOX_KEEP_MS;
}

static void load(tr_nearby_outbox_t *o) {
    FILE *f = o->path[0] ? fopen(o->path, "rb") : NULL;
    if (!f) return;
    long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    char *text = size > 0 && size <= FILE_MAX && fseek(f, 0, SEEK_SET) == 0 ? malloc((size_t)size) : NULL;
    size_t got = text ? fread(text, 1, (size_t)size, f) : 0;
    fclose(f);
    tr_jv_t *root = got ? tr_json_parse(text, got) : NULL;
    free(text);
    size_t n = 0;
    for (size_t k = 0; tr_jv_is_arr(root) && k < tr_jv_len(root) && n < TR_NEARBY_OUTBOX_MAX; ++k) {
        if (load_one(&o->items[n], tr_jv_at(root, k))) n++;
        else clear(&o->items[n]);
    }
    tr_json_free(root);
}

tr_nearby_outbox_t *tr_nearby_outbox_open(const char *path) {
    tr_nearby_outbox_t *o = calloc(1, sizeof(*o));
    if (!o) return NULL;
    pthread_mutex_init(&o->mu, NULL);
    if (path) snprintf(o->path, sizeof(o->path), "%s", path);
    load(o);
    return o;
}

void tr_nearby_outbox_close(tr_nearby_outbox_t *o) {
    if (!o) return;
    for (size_t k = 0; k < TR_NEARBY_OUTBOX_MAX; ++k) clear(&o->items[k]);
    pthread_mutex_destroy(&o->mu);
    free(o);
}

/* ---- entries ---- */

static item_t *find(tr_nearby_outbox_t *o, const char *id) {
    for (size_t k = 0; k < TR_NEARBY_OUTBOX_MAX; ++k) {
        item_t *it = &o->items[k];
        if (it->used && (strcmp(it->e.id, id) == 0 || strcmp(it->e.tid, id) == 0)) return it;
    }
    return NULL;
}

bool tr_nearby_outbox_add(tr_nearby_outbox_t *o, const tr_nearby_out_t *e, const tr_nearby_source_t *files) {
    tr_nearby_source_t *copy = copy_files(files, e->count);
    pthread_mutex_lock(&o->mu);
    item_t *slot = NULL;
    for (size_t k = 0; copy && k < TR_NEARBY_OUTBOX_MAX; ++k) {
        item_t *it = &o->items[k];
        if (!it->used) {
            slot = it;
            break;
        }
        if (it->e.over && (!slot || it->at_ms < slot->at_ms)) slot = it;
    }
    if (slot) {
        clear(slot);
        *slot = (item_t){.used = true, .e = *e, .files = copy, .at_ms = clock_ms(CLOCK_REALTIME)};
        slot->e.running = true;
        save(o);
    }
    pthread_mutex_unlock(&o->mu);
    if (!slot) tr_nearby_sources_free(copy, e->count);
    return slot != NULL;
}

bool tr_nearby_outbox_get(tr_nearby_outbox_t *o, const char *id, tr_nearby_out_t *out, tr_nearby_source_t **files) {
    pthread_mutex_lock(&o->mu);
    const item_t *it = find(o, id);
    if (it) *out = it->e;
    if (it && files) *files = copy_files(it->files, it->e.count);
    const bool ok = it && (!files || *files);
    pthread_mutex_unlock(&o->mu);
    return ok;
}

void tr_nearby_outbox_ended(tr_nearby_outbox_t *o, const char *tid, uint64_t done, const char *by, const char *why) {
    pthread_mutex_lock(&o->mu);
    item_t *it = find(o, tid);
    if (it) {
        const int64_t now = clock_ms(CLOCK_REALTIME);
        it->e.running = false;
        if (done > it->e.done) { /* it moved: the week and the steps begin again */
            it->at_ms = now;
            it->e.tries = 0;
        }
        it->e.done = done;
        if (strcmp(it->e.by, "me") != 0) snprintf(it->e.by, sizeof(it->e.by), "%s", by);
        if (!why && now - it->at_ms > TR_NEARBY_OUTBOX_KEEP_MS) why = "connection";
        if (why) {
            it->e.over = true;
            it->at_ms = now;
            snprintf(it->e.why, sizeof(it->e.why), "%s", why);
        } else {
            if (it->e.tries < 6) it->e.tries++;
            const bool minute = it->e.tries >= 6 || strcmp(by, "them") == 0;
            it->e.try_ms = clock_ms(CLOCK_MONOTONIC) + (minute ? PAUSED_MS : (int64_t)1000 << it->e.tries);
        }
        save(o);
    }
    pthread_mutex_unlock(&o->mu);
}

void tr_nearby_outbox_plain(tr_nearby_outbox_t *o, const char *tid) {
    pthread_mutex_lock(&o->mu);
    item_t *it = find(o, tid);
    if (it) {
        it->e.plain = true;
        save(o);
    }
    pthread_mutex_unlock(&o->mu);
}

bool tr_nearby_outbox_pause(tr_nearby_outbox_t *o, const char *id, const char *by) {
    pthread_mutex_lock(&o->mu);
    item_t *it = find(o, id);
    const bool ok = it && !it->e.over && !it->e.plain;
    if (ok) {
        snprintf(it->e.by, sizeof(it->e.by), "%s", by);
        it->e.tries = 0;
        it->e.try_ms = 0;
        it->at_ms = clock_ms(CLOCK_REALTIME);
        save(o);
    }
    pthread_mutex_unlock(&o->mu);
    return ok;
}

void tr_nearby_outbox_remove(tr_nearby_outbox_t *o, const char *id) {
    pthread_mutex_lock(&o->mu);
    item_t *it = find(o, id);
    if (it) {
        clear(it);
        save(o);
    }
    pthread_mutex_unlock(&o->mu);
}

bool tr_nearby_outbox_next(tr_nearby_outbox_t *o, bool (*ready)(void *user, const char *peer), void *user,
                           tr_nearby_out_t *out, tr_nearby_source_t **files) {
    const int64_t now = clock_ms(CLOCK_MONOTONIC);
    bool found = false;
    pthread_mutex_lock(&o->mu);
    for (size_t k = 0; k < TR_NEARBY_OUTBOX_MAX && !found; ++k) {
        item_t *it = &o->items[k];
        if (!it->used || it->e.over || it->e.running || strcmp(it->e.by, "me") == 0 || now < it->e.try_ms) continue;
        bool same = false;
        for (size_t j = 0; j < TR_NEARBY_OUTBOX_MAX; ++j) {
            same = same || (o->items[j].used && o->items[j].e.running && strcmp(o->items[j].e.peer, it->e.peer) == 0);
        }
        if (same || !ready(user, it->e.peer) || !(*files = copy_files(it->files, it->e.count))) continue;
        it->e.running = true;
        *out = it->e;
        found = true;
    }
    pthread_mutex_unlock(&o->mu);
    return found;
}

size_t tr_nearby_outbox_list(tr_nearby_outbox_t *o, tr_nearby_out_t *out, size_t cap) {
    size_t n = 0;
    pthread_mutex_lock(&o->mu);
    for (size_t k = 0; k < TR_NEARBY_OUTBOX_MAX && n < cap; ++k) {
        if (o->items[k].used && !o->items[k].e.over) out[n++] = o->items[k].e;
    }
    pthread_mutex_unlock(&o->mu);
    return n;
}
