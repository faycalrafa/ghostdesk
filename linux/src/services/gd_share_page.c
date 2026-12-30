#include "gd_share_internal.h"

#include "gd_cast.h"
#include "nearby/tr_nearby_direct.h"

#include "tr_proc.h"

#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Weak: as in gd_share_serve.c. */
#pragma weak gd_services_cast
#pragma weak gd_cast_end_shared

/* Shared folders as the hub page sees them: this computer's and another device's. */

#define PICK_MS 300000

static const char *const VISITS[] = {"none", "opening", "open", "closed"};
static const char *const MOVES[] = {"none", "running", "done", "failed", "cancelled"};
static const char *const PICKS[] = {"idle", "open", "done", "unavailable"};

static void add_shares(const gd_folder_t *f, tr_jb_t *jb) {
    tr_jb_kv_arr_begin(jb, "shares");
    for (size_t i = 0; i < f->store.count; ++i) {
        const gd_share_t *s = &f->store.list[i];
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", s->id);
        tr_jb_kv_str(jb, "name", s->name);
        tr_jb_kv_str(jb, "path", s->path);
        tr_jb_kv_str(jb, "level", gd_share_level_name(s->level));
        tr_jb_kv_arr_begin(jb, "devices");
        for (size_t k = 0; k < s->devices; ++k) tr_jb_str(jb, s->device[k]);
        tr_jb_arr_end(jb);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
}

static void add_visit(const visit_t *v, tr_jb_t *jb) {
    tr_jb_key(jb, "visit");
    if (v->state == VISIT_NONE) {
        tr_jb_null(jb);
        return;
    }
    tr_jb_obj_begin(jb);
    tr_jb_kv_str(jb, "device", v->device);
    tr_jb_kv_str(jb, "state", VISITS[v->state]);
    tr_jb_kv_str(jb, "why", v->why);
    tr_jb_kv_arr_begin(jb, "shares");
    for (size_t i = 0; i < v->shares; ++i) {
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "id", v->offered[i].id);
        tr_jb_kv_str(jb, "name", v->offered[i].name);
        tr_jb_kv_str(jb, "level", gd_share_level_name(v->offered[i].level));
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    tr_jb_kv_str(jb, "share", v->share);
    tr_jb_kv_str(jb, "path", v->path);
    tr_jb_kv_arr_begin(jb, "entries");
    for (size_t i = 0; i < v->count; ++i) {
        const gd_share_entry_t *e = &v->entries[i];
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "name", e->name);
        tr_jb_kv_bool(jb, "dir", e->dir);
        tr_jb_kv_uint(jb, "size", e->size);
        tr_jb_kv_int(jb, "mtime", e->mtime);
        tr_jb_obj_end(jb);
    }
    tr_jb_arr_end(jb);
    tr_jb_kv_bool(jb, "more", v->more);
    tr_jb_kv_bool(jb, "loading", v->list_r != 0);
    tr_jb_kv_bool(jb, "working", v->op_r != 0);
    tr_jb_kv_str(jb, "note", v->note);
    tr_jb_obj_end(jb);
}

void gd_share_state(void *self, tr_jb_t *jb) {
    gd_folder_t *f = self;
    pthread_mutex_lock(&f->mu);
    add_shares(f, jb);
    tr_jb_kv_obj_begin(jb, "pick");
    tr_jb_kv_str(jb, "state", PICKS[f->pick]);
    tr_jb_kv_uint(jb, "n", f->pick_n);
    tr_jb_kv_str(jb, "path", f->pick_files ? "" : f->picked);
    tr_jb_kv_arr_begin(jb, "files");
    for (const char *p = f->picked; f->pick_files && *p;) {
        const size_t len = strcspn(p, "\n");
        char one[PATH_MAX];
        snprintf(one, sizeof(one), "%.*s", (int)len, p);
        tr_jb_str(jb, one);
        p += len + (p[len] == '\n');
    }
    tr_jb_arr_end(jb);
    tr_jb_obj_end(jb);
    const visit_t *v = &f->visit;
    add_visit(v, jb);
    gd_share_look_json(f, jb);
    tr_jb_key(jb, "transfer");
    if (v->move == MOVE_NONE) {
        tr_jb_null(jb);
    } else {
        tr_jb_obj_begin(jb);
        tr_jb_kv_str(jb, "op", v->put ? "put" : "get");
        tr_jb_kv_str(jb, "name", v->name);
        tr_jb_kv_uint(jb, "done", v->done);
        tr_jb_kv_uint(jb, "total", v->size);
        tr_jb_kv_uint(jb, "left", v->queued - v->next);
        tr_jb_kv_uint(jb, "speed", v->move == MOVE_RUNNING ? (uint64_t)v->speed : 0);
        tr_jb_kv_str(jb, "state", MOVES[v->move]);
        tr_jb_kv_str(jb, "why", v->move_why);
        tr_jb_obj_end(jb);
    }
    pthread_mutex_unlock(&f->mu);
}

/* ---- choosing a folder, or files to upload ---- */

/* Every line is an absolute path that the page may be told. */
static bool chosen_ok(const char *text, bool files) {
    if (!files && strchr(text, '\n')) return false;
    for (const char *p = text; *p;) {
        const size_t len = strcspn(p, "\n");
        if (p[0] != '/' || len >= PATH_MAX || gd_share_text(p, len) < 0) return false;
        p += len + (p[len] == '\n');
    }
    return text[0] != '\0';
}

static void *pick_main(void *arg) {
    gd_folder_t *f = arg;
    pthread_mutex_lock(&f->mu);
    const bool files = f->pick_files;
    pthread_mutex_unlock(&f->mu);
    const bool kde = tr_proc_find_in_path("kdialog");
    const char *const kfolder[] = {"kdialog", "--getexistingdirectory", NULL};
    const char *const zfolder[] = {"zenity", "--file-selection", "--directory", NULL};
    const char *const kfiles[] = {"kdialog", "--getopenfilename", "--multiple", "--separate-output", NULL};
    const char *const zfiles[] = {"zenity", "--file-selection", "--multiple", "--separator=\n", NULL};
    char *out = NULL;
    size_t len = 0;
    int code = 1;
    const bool ran = tr_proc_capture_cancellable(files ? (kde ? kfiles : zfiles) : (kde ? kfolder : zfolder), PICK_MS,
                                                 PICKED_MAX, false, &f->stopping, &out, &len, &code) == 0;
    while (ran && out && len && out[len - 1] == '\n') out[--len] = '\0';
    pthread_mutex_lock(&f->mu);
    const bool chosen = ran && code == 0 && out && len && len < (files ? sizeof(f->picked) : (size_t)PATH_MAX) &&
                        strlen(out) == len && chosen_ok(out, files);
    snprintf(f->picked, sizeof(f->picked), "%s", chosen ? out : "");
    f->pick = chosen ? PICK_DONE : PICK_IDLE;
    pthread_mutex_unlock(&f->mu);
    free(out);
    gd_services_changed(f->services);
    return NULL;
}

/* One dialog at a time; an open one stays what it is. */
static void pick(gd_folder_t *f, bool files) {
    if (f->pick == PICK_OPEN) return;
    if (f->picking) pthread_join(f->picker, NULL); /* it has said its result already */
    f->picking = false;
    f->picked[0] = '\0';
    f->pick_files = files;
    f->pick_n++;
    if (!tr_proc_find_in_path("kdialog") && !tr_proc_find_in_path("zenity")) {
        f->pick = PICK_UNAVAILABLE;
        return;
    }
    f->pick = PICK_OPEN;
    f->picking = pthread_create(&f->picker, NULL, pick_main, f) == 0;
    if (!f->picking) f->pick = PICK_UNAVAILABLE;
}

/* ---- actions ---- */

static int fail(int status, const char *why, char *err, size_t cap) {
    snprintf(err, cap, "%s", why);
    return status;
}

/* Only paired devices and friends can be named by a share. */
static bool take_devices(gd_folder_t *f, const tr_jv_t *list, gd_share_t *s) {
    if (!tr_jv_is_arr(list) || tr_jv_len(list) > GD_SHARE_DEVICES_MAX) return false;
    s->devices = 0;
    for (size_t i = 0; i < tr_jv_len(list); ++i) {
        const tr_jv_t *v = tr_jv_at(list, i);
        if (!gd_share_device_ok(v)) return false;
        const char *id = v->u.str.s;
        if (!tr_nearby_trust_find(f->trust, id, NULL) &&
            !tr_nearby_friends_find(tr_nearby_friends_of(f->n), id, NULL)) {
            return false;
        }
        if (!gd_share_store_names(s, id)) snprintf(s->device[s->devices++], sizeof(s->device[0]), "%s", id);
    }
    return true;
}

static int add_or_edit(gd_folder_t *f, const tr_jv_t *body, bool add, char *err, size_t cap) {
    const char *id = gd_share_str(tr_jv_get(body, "id"));
    const tr_jv_t *name = tr_jv_get(body, "name"), *level = tr_jv_get(body, "level"),
                  *devices = tr_jv_get(body, "devices");
    gd_share_t *at = !add && id ? gd_share_store_find(&f->store, id) : NULL;
    if (!add && !at) return fail(404, "That folder is not shared.", err, cap);
    if (add && f->store.count >= GD_SHARES_MAX) return fail(409, "32 folders are shared already.", err, cap);
    gd_share_t *next = calloc(1, sizeof(*next)), *was = calloc(1, sizeof(*was));
    int status = next && was ? 200 : fail(503, "Not enough memory.", err, cap);
    if (status == 200 && !add) *next = *at, *was = *at;
    if (status == 200 && add) {
        const char *path = gd_share_str(tr_jv_get(body, "path"));
        unsigned char raw[8];
        if (!path || !gd_share_resolve(path, next->path)) {
            status = fail(400, "That folder cannot be shared.", err, cap);
        } else if (RAND_bytes(raw, sizeof(raw)) != 1) {
            status = fail(503, "The folder could not be shared.", err, cap);
        } else {
            for (size_t i = 0; i < sizeof(raw); ++i) snprintf(next->id + 2 * i, 3, "%02x", raw[i]);
        }
    }
    if (status == 200 && (add || name)) {
        if (!gd_share_label_ok(name)) status = fail(400, "A name is 1 to 48 characters.", err, cap);
        else snprintf(next->name, sizeof(next->name), "%s", name->u.str.s);
    }
    if (status == 200 && (add || level) && !gd_share_level_parse(gd_share_str(level), &next->level)) {
        status = fail(400, "Invalid request.", err, cap);
    }
    if (status == 200 && devices && !take_devices(f, devices, next)) {
        status = fail(400, "Only paired devices and friends can be chosen.", err, cap);
    }
    if (status == 200) {
        gd_share_t *to = add ? &f->store.list[f->store.count++] : at;
        *to = *next;
        if (!gd_share_store_save(&f->store)) {
            if (add) f->store.count--;
            else *to = *was;
            status = fail(503, "This setting could not be saved.", err, cap);
        }
    }
    free(next);
    free(was);
    return status;
}

static int remove_share(gd_folder_t *f, const tr_jv_t *body, char *err, size_t cap) {
    const char *id = gd_share_str(tr_jv_get(body, "id"));
    gd_share_t *at = id ? gd_share_store_find(&f->store, id) : NULL;
    if (!at) return fail(404, "That folder is not shared.", err, cap);
    const size_t i = (size_t)(at - f->store.list), after = f->store.count - i - 1;
    gd_share_t *was = malloc(sizeof(*was));
    if (!was) return fail(503, "Not enough memory.", err, cap);
    *was = *at;
    memmove(at, at + 1, after * sizeof(*at));
    f->store.count--;
    int status = 200;
    if (!gd_share_store_save(&f->store)) {
        memmove(at + 1, at, after * sizeof(*at));
        *at = *was;
        f->store.count++;
        status = fail(503, "This setting could not be saved.", err, cap);
    }
    free(was);
    return status;
}

static int browse(gd_folder_t *f, const tr_jv_t *body, char *err, size_t cap) {
    const tr_jv_t *device = tr_jv_get(body, "device");
    if (!gd_share_device_ok(device)) return fail(400, "Invalid request.", err, cap);
    gd_share_visit_reset(f);
    f->visit.move = MOVE_NONE;
    if (!tr_nearby_channel_open(f->n, device->u.str.s, SERVICE, "{}", NULL, f->visit.channel, err, cap)) return 409;
    snprintf(f->visit.device, sizeof(f->visit.device), "%s", device->u.str.s);
    f->visit.state = VISIT_OPENING;
    return 200;
}

static int upload(gd_folder_t *f, const char *share, const char *path, const tr_jv_t *files, char *err,
                  size_t cap) {
    const size_t count = tr_jv_len(files);
    if (!tr_jv_is_arr(files) || count < 1 || count > PUTS_MAX) return fail(400, "Choose 1 to 64 files.", err, cap);
    char *copy[PUTS_MAX];
    size_t n = 0;
    for (; n < count; ++n) {
        const char *file = gd_share_str(tr_jv_at(files, n));
        struct stat st;
        if (!file || file[0] != '/' || stat(file, &st) != 0 || !S_ISREG(st.st_mode) || !(copy[n] = strdup(file))) break;
    }
    if (n < count) {
        while (n) free(copy[--n]);
        return fail(400, "A file could not be read.", err, cap);
    }
    if (!gd_share_visit_put(f, share, path, copy, count)) return fail(409, "A transfer is running.", err, cap);
    return 200;
}

/* What is asked of the device whose folders are open. */
static int visit(gd_folder_t *f, const char *what, const tr_jv_t *body, char *err, size_t cap) {
    visit_t *v = &f->visit;
    if (v->state != VISIT_OPEN || !v->ch) return fail(409, "Not connected to that device.", err, cap);
    const char *share = gd_share_str(tr_jv_get(body, "share")), *path = gd_share_str(tr_jv_get(body, "path"));
    size_t i = 0;
    while (share && i < v->shares && strcmp(v->offered[i].id, share) != 0) ++i;
    if (!share || i >= v->shares) return fail(404, "That folder is not shared with this computer.", err, cap);
    if (!path || !gd_share_path_ok(path, strlen(path))) return fail(400, "That name cannot be used.", err, cap);
    if (!strcmp(what, "list")) {
        const tr_jv_t *a = tr_jv_get(body, "after");
        const char *after = a ? gd_share_str(a) : "";
        if (!after) return fail(400, "Invalid request.", err, cap);
        gd_share_visit_list(f, share, path, after);
        return 200;
    }
    if (!strcmp(what, "put")) return upload(f, share, path, tr_jv_get(body, "files"), err, cap);
    if (!path[0]) return fail(400, "Invalid request.", err, cap);
    if (!strcmp(what, "get")) {
        return gd_share_visit_get(f, share, path) ? 200 : fail(409, "A transfer is running.", err, cap);
    }
    const char *to = NULL;
    if (!strcmp(what, "rename")) {
        to = gd_share_str(tr_jv_get(body, "to"));
        if (!to || !to[0] || !gd_share_path_ok(to, strlen(to))) {
            return fail(400, "That name cannot be used.", err, cap);
        }
    }
    const bool recursive = !strcmp(what, "delete") && tr_jv_bool(tr_jv_get(body, "recursive"), false);
    return gd_share_visit_change(f, what, share, path, to, recursive)
               ? 200 : fail(409, "Still working on the last change.", err, cap);
}

/* With the lock held. */
static int run(gd_folder_t *f, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    if (!strcmp(what, "add")) return add_or_edit(f, body, true, err, cap);
    if (!strcmp(what, "edit")) return add_or_edit(f, body, false, err, cap);
    if (!strcmp(what, "remove")) return remove_share(f, body, err, cap);
    if (!strcmp(what, "pick")) {
        pick(f, tr_jv_bool(tr_jv_get(body, "files"), false));
        if (f->pick == PICK_UNAVAILABLE) return fail(503, "unavailable", err, cap);
        tr_jb_obj_begin(out);
        tr_jb_kv_uint(out, "n", f->pick_n);
        tr_jb_obj_end(out);
        return 200;
    }
    if (!strcmp(what, "browse")) return browse(f, body, err, cap);
    if (!strcmp(what, "look")) {
        f->looked_ms = gd_share_now_ms();
        return 200;
    }
    if (!strcmp(what, "cancel")) {
        gd_share_visit_cancel(f);
        return 200;
    }
    static const char *const asks[] = {"list", "get", "put", "rename", "mkdir", "delete"};
    for (size_t i = 0; i < sizeof(asks) / sizeof(asks[0]); ++i) {
        if (!strcmp(what, asks[i])) return visit(f, what, body, err, cap);
    }
    return fail(404, "Endpoint not implemented", err, cap);
}

/* Only listing works over Bluetooth. Before anything else, a direct network is asked for and the
 * folders are opened again over it; without one, the other device answers "slow". Without the lock:
 * this takes a while. */
static void make_fast(gd_folder_t *f, const char *what) {
    static const char *const slow[] = {"get", "put", "rename", "mkdir", "delete"};
    size_t i = 0;
    while (i < sizeof(slow) / sizeof(slow[0]) && strcmp(what, slow[i]) != 0) ++i;
    if (i == sizeof(slow) / sizeof(slow[0])) return;
    char device[sizeof(f->visit.device)], share[sizeof(f->visit.share)], path[sizeof(f->visit.path)];
    pthread_mutex_lock(&f->mu);
    visit_t *v = &f->visit;
    const bool bluetooth = v->state == VISIT_OPEN && v->ch && tr_nearby_channel_via_bluetooth(v->ch);
    memcpy(device, v->device, sizeof(device));
    memcpy(share, v->share, sizeof(share));
    memcpy(path, v->path, sizeof(path));
    pthread_mutex_unlock(&f->mu);
    if (!bluetooth || !tr_nearby_try_fast(f->n, device)) return;

    char err[128];
    pthread_mutex_lock(&f->mu);
    if (strcmp(v->device, device) == 0 && v->state == VISIT_OPEN && tr_nearby_channel_via_bluetooth(v->ch)) {
        gd_share_visit_reset(f);
        v->move = MOVE_NONE;
        if (tr_nearby_channel_open(f->n, device, SERVICE, "{}", NULL, v->channel, err, sizeof(err))) {
            snprintf(v->device, sizeof(v->device), "%s", device);
            v->state = VISIT_OPENING;
        }
    }
    for (int wait = 0; wait < 150 && v->state == VISIT_OPENING; ++wait) {
        pthread_mutex_unlock(&f->mu);
        usleep(100000);
        pthread_mutex_lock(&f->mu);
    }
    if (v->state == VISIT_OPEN && v->ch && share[0]) gd_share_visit_list(f, share, path, "");
    pthread_mutex_unlock(&f->mu);
}

int gd_share_action(void *self, const char *what, const tr_jv_t *body, tr_jb_t *out, char *err, size_t cap) {
    gd_folder_t *f = self;
    make_fast(f, what);
    pthread_mutex_lock(&f->mu);
    const int status = run(f, what, body, out, err, cap);
    pthread_cond_signal(&f->cond); /* shares may have changed, or bytes may wait */
    pthread_mutex_unlock(&f->mu);
    /* A cast of a shared file does not outlive a change of the shares; without the lock. */
    if (status == 200 && (!strcmp(what, "remove") || !strcmp(what, "edit")) && gd_services_cast && gd_cast_end_shared) {
        gd_cast_t *cast = gd_services_cast(f->services);
        if (cast) gd_cast_end_shared(cast);
    }
    gd_services_changed(f->services);
    return status;
}
