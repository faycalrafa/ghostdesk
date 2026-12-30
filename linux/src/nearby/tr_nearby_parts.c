#include "tr_nearby_parts.h"

#include "tr_json.h"
#include "tr_settings.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define FILE_MAX (8L << 20)

typedef struct {
    bool used, taken;
    tr_nearby_part_info_t i;
    tr_nearby_file_t *files;
    int64_t at_ms;
} item_t;

struct tr_nearby_parts {
    char path[1024];
    pthread_mutex_t mu;
    item_t items[TR_NEARBY_PARTS_MAX];
};

static int64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* Only a part of ours is ever removed: the name is checked, as the list is a file. */
static void drop_part(item_t *it) {
    const char *slash = strrchr(it->i.location, '/');
    if (slash && strncmp(slash + 1, ".ghostdesk.part.", 16) == 0) (void)unlink(it->i.location);
    it->i.location[0] = '\0';
    it->i.at = 0;
}

static void clear(item_t *it) {
    free(it->files);
    memset(it, 0, sizeof(*it));
}

static void prune(tr_nearby_parts_t *p) {
    const int64_t now = now_ms();
    for (size_t k = 0; k < TR_NEARBY_PARTS_MAX; ++k) {
        item_t *it = &p->items[k];
        if (!it->used || it->taken || now - it->at_ms <= TR_NEARBY_PARTS_KEEP_MS) continue;
        drop_part(it);
        clear(it);
    }
}

static void save(tr_nearby_parts_t *p) {
    if (!p->path[0]) return;
    tr_jb_t jb;
    tr_jb_init(&jb, 1024);
    tr_jb_arr_begin(&jb);
    for (size_t k = 0; k < TR_NEARBY_PARTS_MAX; ++k) {
        const item_t *it = &p->items[k];
        if (!it->used) continue;
        tr_jb_obj_begin(&jb);
        tr_jb_kv_str(&jb, "tid", it->i.tid);
        tr_jb_kv_str(&jb, "id", it->i.id);
        tr_jb_kv_str(&jb, "peer", it->i.peer);
        tr_jb_kv_str(&jb, "name", it->i.peer_name);
        tr_jb_kv_str(&jb, "type", it->i.peer_type);
        tr_jb_kv_arr_begin(&jb, "files");
        for (size_t f = 0; f < it->i.count; ++f) {
            tr_jb_obj_begin(&jb);
            tr_jb_kv_str(&jb, "name", it->files[f].name);
            tr_jb_kv_uint(&jb, "size", it->files[f].size);
            tr_jb_obj_end(&jb);
        }
        tr_jb_arr_end(&jb);
        tr_jb_kv_uint(&jb, "file", it->i.file);
        tr_jb_kv_str(&jb, "location", it->i.location);
        tr_jb_kv_str(&jb, "where", it->i.where);
        tr_jb_kv_str(&jb, "by", it->i.by);
        tr_jb_kv_int(&jb, "at_ms", it->at_ms);
        tr_jb_obj_end(&jb);
    }
    tr_jb_arr_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (json) (void)tr_settings_write_atomic_0600(p->path, json, len);
    free(json);
}

static void copy_of(char *out, size_t cap, const tr_jv_t *obj, const char *key) {
    snprintf(out, cap, "%s", tr_jv_str(tr_jv_get(obj, key), ""));
}

static void sums(item_t *it) {
    it->i.total = it->i.before = 0;
    for (size_t f = 0; f < it->i.count; ++f) {
        it->i.total += it->files[f].size;
        if (f < it->i.file) it->i.before += it->files[f].size;
    }
}

static bool load_one(item_t *it, const tr_jv_t *o) {
    const tr_jv_t *files = tr_jv_get(o, "files");
    const size_t count = tr_jv_is_arr(files) ? tr_jv_len(files) : 0;
    const int64_t file = tr_jv_i64(tr_jv_get(o, "file"), -1);
    copy_of(it->i.tid, sizeof(it->i.tid), o, "tid");
    copy_of(it->i.id, sizeof(it->i.id), o, "id");
    copy_of(it->i.peer, sizeof(it->i.peer), o, "peer");
    if (strlen(it->i.tid) != 16 || strlen(it->i.id) != 16 || strlen(it->i.peer) != 32 || !count ||
        count > TR_NEARBY_FILES_MAX || file < 0 || (size_t)file > count || !(it->files = calloc(count, sizeof(*it->files)))) {
        return false;
    }
    copy_of(it->i.peer_name, sizeof(it->i.peer_name), o, "name");
    copy_of(it->i.peer_type, sizeof(it->i.peer_type), o, "type");
    copy_of(it->i.location, sizeof(it->i.location), o, "location");
    copy_of(it->i.where, sizeof(it->i.where), o, "where");
    copy_of(it->i.by, sizeof(it->i.by), o, "by");
    for (size_t f = 0; f < count; ++f) {
        copy_of(it->files[f].name, sizeof(it->files[f].name), tr_jv_at(files, f), "name");
        const int64_t size = tr_jv_i64(tr_jv_get(tr_jv_at(files, f), "size"), -1);
        if (size < 0) return false;
        it->files[f].size = (uint64_t)size;
    }
    snprintf(it->i.first, sizeof(it->i.first), "%s", it->files[0].name);
    it->i.count = count;
    it->i.file = (size_t)file;
    it->at_ms = tr_jv_i64(tr_jv_get(o, "at_ms"), 0);
    it->used = true;
    sums(it);
    return true;
}

static void load(tr_nearby_parts_t *p) {
    FILE *f = p->path[0] ? fopen(p->path, "rb") : NULL;
    if (!f) return;
    long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    char *text = size > 0 && size <= FILE_MAX && fseek(f, 0, SEEK_SET) == 0 ? malloc((size_t)size) : NULL;
    size_t got = text ? fread(text, 1, (size_t)size, f) : 0;
    fclose(f);
    tr_jv_t *root = got ? tr_json_parse(text, got) : NULL;
    free(text);
    size_t n = 0;
    for (size_t k = 0; tr_jv_is_arr(root) && k < tr_jv_len(root) && n < TR_NEARBY_PARTS_MAX; ++k) {
        if (load_one(&p->items[n], tr_jv_at(root, k))) n++;
        else clear(&p->items[n]);
    }
    tr_json_free(root);
}

tr_nearby_parts_t *tr_nearby_parts_open(const char *path) {
    tr_nearby_parts_t *p = calloc(1, sizeof(*p));
    if (!p) return NULL;
    pthread_mutex_init(&p->mu, NULL);
    if (path) snprintf(p->path, sizeof(p->path), "%s", path);
    load(p);
    prune(p);
    return p;
}

void tr_nearby_parts_close(tr_nearby_parts_t *p) {
    if (!p) return;
    for (size_t k = 0; k < TR_NEARBY_PARTS_MAX; ++k) clear(&p->items[k]);
    pthread_mutex_destroy(&p->mu);
    free(p);
}

static item_t *of_tid(tr_nearby_parts_t *p, const char *tid) {
    for (size_t k = 0; k < TR_NEARBY_PARTS_MAX; ++k) {
        if (p->items[k].used && strcmp(p->items[k].i.tid, tid) == 0) return &p->items[k];
    }
    return NULL;
}

/* The bytes that are really there, whatever was written down. */
static void measure(item_t *it) {
    struct stat st;
    it->i.at = 0;
    if (it->i.file >= it->i.count || !it->i.location[0]) return;
    if (lstat(it->i.location, &st) != 0 || !S_ISREG(st.st_mode)) {
        it->i.location[0] = '\0';
        return;
    }
    const uint64_t size = it->files[it->i.file].size, have = (uint64_t)st.st_size;
    it->i.at = have < size ? have : size;
}

tr_nearby_part_verdict_t tr_nearby_parts_offer(tr_nearby_parts_t *p, const char *peer, const tr_nearby_offer_t *offer,
                                               tr_nearby_part_info_t *out, const char **why) {
    *why = NULL;
    pthread_mutex_lock(&p->mu);
    prune(p);
    item_t *it = of_tid(p, offer->tid);
    if (it) {
        bool same = strcmp(it->i.peer, peer) == 0 && it->i.count == offer->count;
        for (size_t f = 0; same && f < offer->count; ++f) {
            same = it->files[f].size == offer->files[f].size && strcmp(it->files[f].name, offer->files[f].name) == 0;
        }
        *why = !same                           ? "invalid"
               : strcmp(it->i.by, "gone") == 0 ? "declined"
               : it->i.by[0]                   ? "paused"
               : it->taken                     ? "busy"
                                               : NULL;
        if (!*why) {
            it->taken = true;
            measure(it);
            *out = it->i;
        }
    }
    pthread_mutex_unlock(&p->mu);
    return !it ? TR_NEARBY_PART_NEW : *why ? TR_NEARBY_PART_NO : TR_NEARBY_PART_GO_ON;
}

bool tr_nearby_parts_begin(tr_nearby_parts_t *p, const char *id, const char *peer, const char *peer_name,
                           const tr_nearby_offer_t *offer) {
    pthread_mutex_lock(&p->mu);
    prune(p);
    item_t *slot = NULL;
    /* A free place, else the oldest that is over. */
    for (size_t k = 0; k < TR_NEARBY_PARTS_MAX && !of_tid(p, offer->tid); ++k) {
        item_t *it = &p->items[k];
        if (!it->used) {
            slot = it;
            break;
        }
        const bool over = it->i.file >= it->i.count || strcmp(it->i.by, "gone") == 0;
        if (over && !it->taken && (!slot || it->at_ms < slot->at_ms)) slot = it;
    }
    tr_nearby_file_t *files = slot ? calloc(offer->count, sizeof(*files)) : NULL;
    if (files) {
        clear(slot);
        memcpy(files, offer->files, offer->count * sizeof(*files));
        *slot = (item_t){.used = true, .taken = true, .files = files, .at_ms = now_ms()};
        slot->i.count = offer->count;
        snprintf(slot->i.tid, sizeof(slot->i.tid), "%s", offer->tid);
        snprintf(slot->i.id, sizeof(slot->i.id), "%s", id);
        snprintf(slot->i.peer, sizeof(slot->i.peer), "%s", peer);
        snprintf(slot->i.peer_name, sizeof(slot->i.peer_name), "%s", peer_name);
        snprintf(slot->i.peer_type, sizeof(slot->i.peer_type), "%s", offer->device);
        snprintf(slot->i.first, sizeof(slot->i.first), "%s", files[0].name);
        sums(slot);
        save(p);
    }
    pthread_mutex_unlock(&p->mu);
    return files != NULL;
}

void tr_nearby_parts_at(tr_nearby_parts_t *p, const char *tid, size_t file, const char *location, const char *where) {
    pthread_mutex_lock(&p->mu);
    item_t *it = of_tid(p, tid);
    if (it) {
        it->i.file = file;
        it->i.at = 0;
        snprintf(it->i.location, sizeof(it->i.location), "%s", location);
        if (where && !it->i.where[0]) snprintf(it->i.where, sizeof(it->i.where), "%s", where);
        it->at_ms = now_ms();
        sums(it);
        save(p);
    }
    pthread_mutex_unlock(&p->mu);
}

void tr_nearby_parts_end(tr_nearby_parts_t *p, const char *tid, bool keep) {
    pthread_mutex_lock(&p->mu);
    item_t *it = of_tid(p, tid);
    if (it) {
        it->taken = false;
        const uint64_t was = it->i.at;
        measure(it);
        if (it->i.at != was) it->at_ms = now_ms();
        if (strcmp(it->i.by, "gone") == 0) {
            drop_part(it);
        } else if (!keep) {
            drop_part(it);
            clear(it);
        }
        save(p);
    }
    pthread_mutex_unlock(&p->mu);
}

bool tr_nearby_parts_mark(tr_nearby_parts_t *p, const char *id, const char *by, tr_nearby_part_info_t *out) {
    pthread_mutex_lock(&p->mu);
    item_t *it = of_tid(p, id);
    for (size_t k = 0; !it && k < TR_NEARBY_PARTS_MAX; ++k) {
        if (p->items[k].used && strcmp(p->items[k].i.id, id) == 0) it = &p->items[k];
    }
    const bool ok = it && it->i.file < it->i.count && strcmp(it->i.by, "gone") != 0;
    if (ok) {
        snprintf(it->i.by, sizeof(it->i.by), "%s", by);
        it->at_ms = now_ms();
        if (!it->taken) measure(it);
        if (out) *out = it->i;
        if (strcmp(by, "gone") == 0 && !it->taken) drop_part(it);
        save(p);
    }
    pthread_mutex_unlock(&p->mu);
    return ok;
}

void tr_nearby_parts_by(tr_nearby_parts_t *p, const char *tid, char out[8]) {
    pthread_mutex_lock(&p->mu);
    const item_t *it = of_tid(p, tid);
    snprintf(out, 8, "%s", it ? it->i.by : "");
    pthread_mutex_unlock(&p->mu);
}

size_t tr_nearby_parts_list(tr_nearby_parts_t *p, tr_nearby_part_info_t *out, size_t cap) {
    size_t n = 0;
    pthread_mutex_lock(&p->mu);
    for (size_t k = 0; k < TR_NEARBY_PARTS_MAX && n < cap; ++k) {
        item_t *it = &p->items[k];
        if (!it->used || it->i.file >= it->i.count || strcmp(it->i.by, "gone") == 0) continue;
        if (!it->taken) measure(it);
        out[n++] = it->i;
    }
    pthread_mutex_unlock(&p->mu);
    return n;
}
