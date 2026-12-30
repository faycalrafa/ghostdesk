#include "gd_transfer_log.h"

#include "tr_settings.h"

#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define FILE_NAME "transfers.json"
#define FILE_MAX (4L << 20)
#define SAVE_MS 5000 /* of what only moves */
#define TELL_MS 500
#define KEEP_MS (7LL * 24 * 60 * 60 * 1000)
#define KINDS 3

typedef struct {
    bool used, out;
    char id[49], kind[8], peer[33], name[256], state[12], by[8], why[16], where[1024];
    char *ref;
    size_t count;
    uint64_t size, done;
    double speed;
    int64_t at, end;
} item_t;

struct gd_transfer_log {
    gd_services_t *services;
    tr_nearby_t *n;
    char path[1024];
    pthread_mutex_t mu;
    item_t items[GD_TRANSFER_LOG_MAX];
    int64_t saved_ms, told_ms;
    struct {
        const char *kind;
        gd_transfer_act_fn fn;
        void *user;
    } handler[KINDS];
};

static int64_t wall_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static bool over(const char *state) {
    return strcmp(state, "running") != 0 && strcmp(state, "waiting") != 0 && strcmp(state, "paused") != 0;
}

static void item_json(const item_t *e, tr_jb_t *jb, bool file) {
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "id", e->id);
    tr_jb_kv_str(jb, "kind", e->kind);
    tr_jb_kv_bool(jb, "out", e->out);
    tr_jb_kv_str(jb, "peer", e->peer);
    tr_jb_kv_str(jb, "name", e->name);
    tr_jb_kv_uint(jb, "count", e->count);
    tr_jb_kv_uint(jb, "size", e->size);
    tr_jb_kv_uint(jb, "done", e->done);
    tr_jb_kv_str(jb, "state", e->state);
    tr_jb_kv_str(jb, "by", e->by);
    tr_jb_kv_str(jb, "why", e->why);
    tr_jb_kv_int(jb, "at", e->at);
    tr_jb_kv_int(jb, "end", e->end);
    if (file) {
        tr_jb_kv_str(jb, "where", e->where);
        tr_jb_kv_str(jb, "ref", e->ref ? e->ref : "");
    } else {
        tr_jb_kv_uint(jb, "speed", (uint64_t)e->speed);
        tr_jb_kv_bool(jb, "here", e->where[0] != '\0');
    }
    tr_jb_obj_end(jb);
}

/* ---- the file; with the lock held ---- */

static void save(gd_transfer_log_t *t) {
    if (!t->path[0]) return;
    tr_jb_t jb;
    tr_jb_init(&jb, 4096);
    tr_jb_arr_begin(&jb);
    for (size_t i = 0; i < GD_TRANSFER_LOG_MAX; ++i) {
        if (t->items[i].used) item_json(&t->items[i], &jb, true);
    }
    tr_jb_arr_end(&jb);
    size_t len = 0;
    char *json = tr_jb_take(&jb, &len);
    if (json) (void)tr_settings_write_atomic_0600(t->path, json, len);
    free(json);
    t->saved_ms = wall_ms();
}

static void copy_of(char *out, size_t cap, const tr_jv_t *obj, const char *key) {
    snprintf(out, cap, "%s", tr_jv_str(tr_jv_get(obj, key), ""));
}

static void clear(item_t *e) {
    free(e->ref);
    *e = (item_t){0};
}

static void load(gd_transfer_log_t *t) {
    FILE *f = t->path[0] ? fopen(t->path, "rb") : NULL;
    if (!f) return;
    long size = fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
    char *text = size > 0 && size <= FILE_MAX && fseek(f, 0, SEEK_SET) == 0 ? malloc((size_t)size) : NULL;
    size_t got = text ? fread(text, 1, (size_t)size, f) : 0;
    fclose(f);
    tr_jv_t *root = got ? tr_json_parse(text, got) : NULL;
    free(text);
    const int64_t now = wall_ms();
    for (size_t i = 0; tr_jv_is_arr(root) && i < tr_jv_len(root) && i < GD_TRANSFER_LOG_MAX; ++i) {
        const tr_jv_t *v = tr_jv_at(root, i);
        item_t *e = &t->items[i];
        copy_of(e->id, sizeof(e->id), v, "id");
        copy_of(e->kind, sizeof(e->kind), v, "kind");
        copy_of(e->peer, sizeof(e->peer), v, "peer");
        copy_of(e->name, sizeof(e->name), v, "name");
        copy_of(e->state, sizeof(e->state), v, "state");
        copy_of(e->by, sizeof(e->by), v, "by");
        copy_of(e->why, sizeof(e->why), v, "why");
        copy_of(e->where, sizeof(e->where), v, "where");
        const char *ref = tr_jv_str(tr_jv_get(v, "ref"), "");
        e->ref = ref[0] ? strdup(ref) : NULL;
        e->out = tr_jv_bool(tr_jv_get(v, "out"), false);
        e->count = (size_t)tr_jv_i64(tr_jv_get(v, "count"), 1);
        e->size = (uint64_t)tr_jv_i64(tr_jv_get(v, "size"), 0);
        e->done = (uint64_t)tr_jv_i64(tr_jv_get(v, "done"), 0);
        e->at = tr_jv_i64(tr_jv_get(v, "at"), 0);
        e->end = tr_jv_i64(tr_jv_get(v, "end"), 0);
        e->used = e->id[0] && e->kind[0];
        if (!e->used) {
            clear(e);
        } else if (!over(e->state)) {
            /* A file of the chat that others fetch waits for them. The other services tell in a
             * moment what still goes on; what they do not name ended with the program. */
            const bool waits = e->out && strcmp(e->kind, "chat") == 0 && now - e->at <= KEEP_MS;
            if (strcmp(e->state, "running") == 0 || !waits) snprintf(e->state, sizeof(e->state), "%s", waits ? "waiting" : "failed");
            if (!waits) {
                snprintf(e->why, sizeof(e->why), "connection");
                e->end = now;
            }
        }
    }
    tr_json_free(root);
}

/* ---- entries ---- */

static item_t *find(gd_transfer_log_t *t, const char *id) {
    for (size_t i = 0; i < GD_TRANSFER_LOG_MAX; ++i) {
        if (t->items[i].used && strcmp(t->items[i].id, id) == 0) return &t->items[i];
    }
    return NULL;
}

/* A free place, else the oldest that is over, else the oldest. */
static item_t *place(gd_transfer_log_t *t) {
    item_t *best = NULL;
    for (size_t i = 0; i < GD_TRANSFER_LOG_MAX; ++i) {
        item_t *e = &t->items[i];
        if (!e->used) return e;
        const bool o = over(e->state), b = best && over(best->state);
        if (!best || (o && !b) || (o == b && e->at < best->at)) best = e;
    }
    clear(best);
    return best;
}

#define SET(field, value) snprintf(e->field, sizeof(e->field), "%s", (value) ? (value) : "")

/* True when more than the bytes changed. */
static bool put(gd_transfer_log_t *t, const gd_transfer_t *n) {
    const int64_t now = wall_ms();
    pthread_mutex_lock(&t->mu);
    item_t *e = find(t, n->id);
    const bool added = !e;
    if (!e) {
        e = place(t);
        *e = (item_t){.used = true, .at = now};
        SET(id, n->id);
    }
    const char *state = n->state ? n->state : "failed";
    const bool changed = added || strcmp(e->state, state) != 0 || strcmp(e->by, n->by ? n->by : "") != 0;
    if (over(state) && (added || !over(e->state))) e->end = now;
    if (!over(state)) e->end = 0;
    SET(kind, n->kind);
    SET(peer, n->peer);
    SET(name, n->name);
    SET(state, state);
    SET(by, n->by);
    SET(why, n->why);
    if (n->where && n->where[0]) SET(where, n->where);
    if (n->ref && n->ref[0]) {
        free(e->ref);
        e->ref = strdup(n->ref);
    }
    e->out = n->out;
    e->count = n->count ? n->count : 1;
    e->size = n->size;
    e->done = n->done;
    e->speed = strcmp(state, "running") == 0 ? n->speed : 0;
    if (changed || now - t->saved_ms >= SAVE_MS) save(t);
    pthread_mutex_unlock(&t->mu);
    return changed;
}

void gd_transfer_log_put(gd_transfer_log_t *t, const gd_transfer_t *e) {
    if (t && e && e->id && e->id[0]) (void)put(t, e);
}

static bool put_nearby(gd_transfer_log_t *t, const tr_nearby_transfer_t *n) {
    const bool paused = n->state == TR_NEARBY_PAUSED;
    const char *state = n->state == TR_NEARBY_ACTIVE      ? "running"
                        : n->state == TR_NEARBY_DONE      ? "done"
                        : n->state == TR_NEARBY_CANCELLED ? "cancelled"
                        : paused && n->by[0]              ? "paused"
                        : paused || n->state == TR_NEARBY_WAITING ? "waiting"
                                                                  : "failed";
    const gd_transfer_t e = {.id = n->id, .kind = "send", .out = !n->incoming, .peer = n->peer_id, .name = n->file,
                             .count = n->count, .size = n->total, .done = n->done, .speed = n->speed, .state = state,
                             .by = n->by, .why = n->reason, .where = n->where};
    return put(t, &e);
}

void gd_transfer_log_nearby(gd_transfer_log_t *t, const tr_nearby_transfer_t *n) {
    if (!t) return;
    bool tell = put_nearby(t, n);
    pthread_mutex_lock(&t->mu);
    const int64_t now = wall_ms();
    tell = tell || now - t->told_ms >= TELL_MS || now < t->told_ms;
    if (tell) t->told_ms = now;
    pthread_mutex_unlock(&t->mu);
    if (tell) gd_services_changed(t->services);
}

bool gd_transfer_log_where(gd_transfer_log_t *t, const char *id, char out[1024]) {
    if (!t || !id || !out) return false;
    pthread_mutex_lock(&t->mu);
    const item_t *e = find(t, id);
    const bool ok = e && e->where[0];
    if (ok) snprintf(out, 1024, "%s", e->where);
    pthread_mutex_unlock(&t->mu);
    return ok;
}

/* ---- the page ---- */

static void state_cb(void *self, tr_jb_t *jb) {
    gd_transfer_log_t *t = self;
    pthread_mutex_lock(&t->mu);
    tr_jb_kv_arr_begin(jb, "list");
    for (size_t i = 0; i < GD_TRANSFER_LOG_MAX; ++i) {
        if (t->items[i].used) item_json(&t->items[i], jb, false);
    }
    tr_jb_arr_end(jb);
    pthread_mutex_unlock(&t->mu);
}

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

/* `Send files`: the nearby engine keeps what it needs. */
static int act_send(void *user, const char *what, const gd_transfer_t *e, char *err, size_t cap) {
    gd_transfer_log_t *t = user;
    char id[17];
    bool ok;
    if (!strcmp(what, "again")) {
        if (!e->out) return fail(409, "Ask the other device to send it again.", err, cap);
        if (!tr_nearby_send_again(t->n, e->id, id, err, cap)) return 409;
        pthread_mutex_lock(&t->mu); /* the new one stands for it */
        item_t *old = find(t, e->id);
        if (old) clear(old);
        save(t);
        pthread_mutex_unlock(&t->mu);
        return 200;
    }
    ok = !strcmp(what, "pause")    ? tr_nearby_pause(t->n, e->id)
         : !strcmp(what, "resume") ? tr_nearby_resume(t->n, e->id)
                                   : tr_nearby_cancel(t->n, e->id);
    return ok ? 200 : fail(409, "This transfer cannot do that now.", err, cap);
}

static int clear_over(gd_transfer_log_t *t, const char *id) {
    pthread_mutex_lock(&t->mu);
    bool busy = false;
    for (size_t i = 0; i < GD_TRANSFER_LOG_MAX; ++i) {
        item_t *e = &t->items[i];
        if (!e->used || (id && strcmp(e->id, id) != 0)) continue;
        if (over(e->state)) clear(e);
        else busy = true;
    }
    save(t);
    pthread_mutex_unlock(&t->mu);
    return id && busy ? 409 : 200;
}

static int action_cb(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_transfer_log_t *t = self;
    const char *id = tr_jv_str(tr_jv_get(body, "id"), "");
    int status = 200;
    if (!strcmp(what, "clear")) {
        status = clear_over(t, NULL);
    } else if (!strcmp(what, "remove")) {
        status = clear_over(t, id);
        if (status != 200) (void)fail(status, "Cancel it first.", err, cap);
    } else if (!strcmp(what, "show")) {
        char path[1024];
        struct stat st;
        if (!gd_transfer_log_where(t, id, path) || stat(path, &st) != 0) return fail(404, "That file is not there any more.", err, cap);
        tr_jb_obj_begin(out);
        tr_jb_kv_str(out, "path", path);
        tr_jb_obj_end(out);
        return 200;
    } else if (!strcmp(what, "pause") || !strcmp(what, "resume") || !strcmp(what, "cancel") || !strcmp(what, "again")) {
        item_t copy = {0};
        pthread_mutex_lock(&t->mu);
        const item_t *e = find(t, id);
        if (e) copy = *e;
        copy.ref = e && e->ref ? strdup(e->ref) : NULL;
        pthread_mutex_unlock(&t->mu);
        if (!copy.used) return fail(404, "That transfer is not in the list.", err, cap);
        size_t k = 0;
        while (k < KINDS && (!t->handler[k].kind || strcmp(t->handler[k].kind, copy.kind) != 0)) ++k;
        const gd_transfer_t e2 = {.id = copy.id, .kind = copy.kind, .out = copy.out, .peer = copy.peer, .name = copy.name,
                                  .count = copy.count, .size = copy.size, .done = copy.done, .state = copy.state,
                                  .by = copy.by, .why = copy.why, .where = copy.where, .ref = copy.ref};
        status = over(copy.state) == (strcmp(what, "again") == 0) && k < KINDS
                     ? t->handler[k].fn(t->handler[k].user, what, &e2, err, cap)
                     : fail(409, "This transfer cannot do that now.", err, cap);
        free(copy.ref);
    } else {
        return fail(404, "Endpoint not implemented", err, cap);
    }
    gd_services_changed(t->services);
    return status;
}

static void stop_cb(void *self) {
    gd_transfer_log_t *t = self;
    if (t->path[0]) save(t);
    for (size_t i = 0; i < GD_TRANSFER_LOG_MAX; ++i) clear(&t->items[i]);
    pthread_mutex_destroy(&t->mu);
    free(t);
}

void gd_transfer_log_handler(gd_transfer_log_t *t, const char *kind, gd_transfer_act_fn fn, void *user) {
    for (size_t k = 0; t && k < KINDS; ++k) {
        if (t->handler[k].kind) continue;
        t->handler[k].kind = kind;
        t->handler[k].fn = fn;
        t->handler[k].user = user;
        return;
    }
}

gd_transfer_log_t *gd_transfer_log_new(gd_services_t *s, tr_nearby_trust_t *trust) {
    (void)trust;
    gd_transfer_log_t *t = calloc(1, sizeof(*t));
    if (!t) return NULL;
    t->services = s;
    t->n = gd_services_nearby(s);
    pthread_mutex_init(&t->mu, NULL);
    char dir[900];
    if (tr_settings_config_dir(dir, sizeof(dir))) {
        (void)mkdir(dir, 0700);
        snprintf(t->path, sizeof(t->path), "%s/" FILE_NAME, dir);
    }
    load(t);
    gd_transfer_log_handler(t, "send", act_send, t);
    /* What the engine restored, and what began before this. */
    tr_nearby_transfer_t *list = t->n ? calloc(TR_NEARBY_TRANSFERS_MAX, sizeof(*list)) : NULL;
    size_t count = list ? tr_nearby_transfers(t->n, list, TR_NEARBY_TRANSFERS_MAX) : 0;
    for (size_t i = 0; i < count; ++i) (void)put_nearby(t, &list[i]);
    free(list);
    const gd_service_ops_t ops = {.name = "transfers", .state = state_cb, .action = action_cb, .stop = stop_cb};
    if (gd_services_add(s, &ops, t)) return t;
    t->path[0] = '\0';
    stop_cb(t);
    return NULL;
}
