#include "gd_share_internal.h"
#include "gd_transfer_log.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <time.h>
#include <unistd.h>

/* The folders of another device, as this computer looks into them. Nothing it says is taken
 * unless it answers what was asked here. */

#pragma weak gd_transfer_log_put
#pragma weak gd_services_transfers

#define SPEED_MS 500

static int64_t next_r(visit_t *v) { return v->next_r = v->next_r >= R_MAX ? 1 : v->next_r + 1; }

/* A reason word of the other device, or "storage". */
static void take_why(char out[16], const char *why) {
    size_t n = why ? strlen(why) : 0;
    snprintf(out, 16, "%s", n && n < 16 && strspn(why, "abcdefghijklmnopqrstuvwxyz") == n ? why : "storage");
}

static void free_queue(visit_t *v) {
    for (size_t i = 0; i < v->queued; ++i) free(v->queue[i]);
    v->queued = v->next = 0;
}

/* Closes the files of a transfer; what was half downloaded goes. */
static void release(gd_folder_t *f) {
    visit_t *v = &f->visit;
    if (v->out.fd >= 0) close(v->out.fd);
    v->out = (outflow_t){.fd = -1};
    tr_transfer_abort_upload(f->transfer, &v->down);
    v->started = false;
    v->r = 0;
}

void gd_share_visit_log(gd_folder_t *f) {
    static const char *const states[] = {"", "running", "done", "failed", "cancelled"};
    const visit_t *v = &f->visit;
    gd_transfer_log_t *log = gd_transfer_log_put && gd_services_transfers ? gd_services_transfers(f->services) : NULL;
    const gd_transfer_t e = {.id = v->log_id, .kind = "folder", .out = v->put, .peer = v->device, .name = v->name,
                             .count = v->put && v->queued ? v->queued : 1, .size = v->size, .done = v->done,
                             .speed = v->speed, .state = states[v->move], .why = v->move_why, .where = v->saved,
                             .ref = v->ref};
    if (log && v->move != MOVE_NONE) gd_transfer_log_put(log, &e);
}

/* A new transfer in the list, or the one there when it begins again. `ref`: the direction, the share, the
 * path and the local files, one in each line. */
static void enter(visit_t *v, const char *share, const char *path) {
    size_t len = strlen(share) + strlen(path) + 8;
    for (size_t i = 0; i < v->queued; ++i) len += strlen(v->queue[i]) + 1;
    free(v->ref);
    v->ref = malloc(len);
    size_t at = v->ref ? (size_t)snprintf(v->ref, len, "%s\n%s\n%s", v->put ? "put" : "get", share, path) : 0;
    for (size_t i = 0; v->ref && i < v->queued; ++i) at += (size_t)snprintf(v->ref + at, len - at, "\n%s", v->queue[i]);
    if (!v->log_id[0]) (void)snprintf(v->log_id, sizeof(v->log_id), "dir:%lld%u", (long long)time(NULL), (unsigned)rand() % 1000);
    v->saved[0] = '\0';
    v->speed = 0;
    v->told = 0;
    v->told_ms = gd_share_now_ms();
}

static void finish(gd_folder_t *f, move_state_t state, const char *why) {
    visit_t *v = &f->visit;
    release(f);
    v->move = state;
    take_why(v->move_why, why);
    if (!why) v->move_why[0] = '\0';
    v->speed = 0;
    gd_share_visit_log(f);
    v->log_id[0] = '\0';
    free_queue(v);
    f->progress = true;
}

/* Tells the other device to stop, and ends the transfer here. */
static void abandon(gd_folder_t *f, move_state_t state, const char *why) {
    visit_t *v = &f->visit;
    if (v->r && v->ch) {
        tr_jb_t jb;
        gd_share_begin(&jb, "cancel", v->r);
        (void)gd_share_send(v->ch, &jb);
    }
    finish(f, state, why);
}

static void clear_folder(visit_t *v) {
    free(v->entries);
    v->entries = NULL;
    v->count = 0;
    v->more = false;
    v->list_r = v->op_r = 0;
    v->share[0] = v->path[0] = '\0';
}

void gd_share_visit_reset(gd_folder_t *f) {
    visit_t *v = &f->visit;
    if (v->move == MOVE_RUNNING) finish(f, MOVE_CANCELLED, NULL);
    release(f);
    free_queue(v);
    clear_folder(v);
    free(v->pending);
    free(v->ref);
    if (v->ch) {
        tr_nearby_channel_close(v->ch, "ended");
        tr_nearby_channel_unref(v->ch);
    }
    const int64_t r = v->next_r;
    memset(v, 0, sizeof(*v));
    v->next_r = r;
    v->out.fd = v->down.fd = -1;
}

static const offered_t *offered(const visit_t *v, const char *id) {
    for (size_t i = 0; i < v->shares; ++i) {
        if (strcmp(v->offered[i].id, id) == 0) return &v->offered[i];
    }
    return NULL;
}

static void take_shares(gd_folder_t *f, const tr_jv_t *root) {
    visit_t *v = &f->visit;
    const tr_jv_t *list = tr_jv_get(root, "shares");
    v->shares = 0;
    for (size_t i = 0; i < tr_jv_len(list) && v->shares < GD_SHARES_MAX; ++i) {
        const tr_jv_t *s = tr_jv_at(list, i), *name = tr_jv_get(s, "name");
        const char *id = gd_share_str(tr_jv_get(s, "id")), *level = gd_share_str(tr_jv_get(s, "level"));
        offered_t *to = &v->offered[v->shares];
        if (!id || strlen(id) != GD_SHARE_ID_LEN || strspn(id, "0123456789abcdef") != GD_SHARE_ID_LEN ||
            !gd_share_label_ok(name) || !gd_share_level_parse(level, &to->level)) {
            continue;
        }
        snprintf(to->id, sizeof(to->id), "%s", id);
        snprintf(to->name, sizeof(to->name), "%s", name->u.str.s);
        v->shares++;
    }
    if (v->share[0] && !offered(v, v->share)) clear_folder(v);
}

/* What `ref` says, on the open visit. False when the folder is not shared any more. */
static bool begin_again(gd_folder_t *f, const char *ref) {
    char *copy = strdup(ref), *files[PUTS_MAX], *rest = copy;
    const char *op = copy ? strsep(&rest, "\n") : NULL, *share = op ? strsep(&rest, "\n") : NULL,
               *path = share ? strsep(&rest, "\n") : NULL;
    bool ok = path && offered(&f->visit, share) && gd_share_path_ok(path, strlen(path));
    if (ok && strcmp(op, "get") == 0) {
        ok = gd_share_visit_get(f, share, path);
    } else if (ok) {
        size_t n = 0;
        for (const char *one; n < PUTS_MAX && (one = strsep(&rest, "\n"));) {
            if (one[0] == '/' && (files[n] = strdup(one))) n++;
        }
        ok = n > 0 && gd_share_visit_put(f, share, path, files, n);
    }
    free(copy);
    return ok;
}

int gd_share_transfer(void *user, const char *what, const gd_transfer_t *t, char *err, size_t cap) {
    gd_folder_t *f = user;
    visit_t *v = &f->visit;
    int status = 200;
    pthread_mutex_lock(&f->mu);
    if (!strcmp(what, "cancel")) {
        if (strcmp(v->log_id, t->id) == 0) gd_share_visit_cancel(f);
    } else if (strcmp(what, "again") != 0 || !t->ref || !t->ref[0]) {
        status = 409;
        snprintf(err, cap, "Transfers of shared folders cannot be paused.");
    } else if (v->move == MOVE_RUNNING) {
        status = 409;
        snprintf(err, cap, "A transfer is running.");
    } else if (v->state == VISIT_OPEN && v->ch && strcmp(v->device, t->peer) == 0) {
        snprintf(v->log_id, sizeof(v->log_id), "%s", t->id);
        if (!begin_again(f, t->ref)) {
            v->log_id[0] = '\0';
            status = 404;
            snprintf(err, cap, "That folder is not shared with this computer.");
        }
    } else {
        gd_share_visit_reset(f);
        if (tr_nearby_channel_open(f->n, t->peer, SERVICE, "{}", NULL, v->channel, err, cap)) {
            snprintf(v->device, sizeof(v->device), "%s", t->peer);
            snprintf(v->log_id, sizeof(v->log_id), "%s", t->id);
            v->pending = strdup(t->ref);
            v->state = VISIT_OPENING;
        } else {
            status = 409;
        }
    }
    pthread_cond_signal(&f->cond);
    pthread_mutex_unlock(&f->mu);
    return status;
}

void gd_share_visit_open(gd_folder_t *f, tr_nearby_channel_t *ch, const tr_jv_t *args) {
    visit_t *v = &f->visit;
    if (v->state != VISIT_OPENING || strcmp(v->channel, tr_nearby_channel_id(ch)) != 0) {
        tr_nearby_channel_close(ch, "ended");
        return;
    }
    v->ch = tr_nearby_channel_ref(ch);
    v->state = VISIT_OPEN;
    take_shares(f, args);
    char *ref = v->pending;
    v->pending = NULL;
    if (ref && !begin_again(f, ref)) snprintf(v->note, sizeof(v->note), "missing");
    free(ref);
}

void gd_share_visit_closed(gd_folder_t *f, const char *reason) {
    visit_t *v = &f->visit;
    if (v->move == MOVE_RUNNING) finish(f, MOVE_FAILED, "storage");
    clear_folder(v);
    v->shares = 0;
    v->state = VISIT_CLOSED;
    take_why(v->why, reason);
    if (v->ch) tr_nearby_channel_unref(v->ch);
    v->ch = NULL;
}

void gd_share_visit_list(gd_folder_t *f, const char *share, const char *path, const char *after) {
    visit_t *v = &f->visit;
    if (!after[0] || strcmp(v->share, share) != 0 || strcmp(v->path, path) != 0) {
        v->count = 0;
        v->more = false;
        v->append = false;
    } else {
        v->append = true;
    }
    snprintf(v->share, sizeof(v->share), "%s", share);
    snprintf(v->path, sizeof(v->path), "%s", path);
    v->note[0] = '\0';
    v->list_r = next_r(v);
    tr_jb_t jb;
    gd_share_begin(&jb, "list", v->list_r);
    tr_jb_kv_str(&jb, "share", share);
    tr_jb_kv_str(&jb, "path", path);
    if (after[0]) tr_jb_kv_str(&jb, "after", after);
    (void)gd_share_send(v->ch, &jb);
}

/* The folder shown, again: something in it changed. */
static void relist(gd_folder_t *f) {
    char share[sizeof(f->visit.share)], path[sizeof(f->visit.path)];
    memcpy(share, f->visit.share, sizeof(share));
    memcpy(path, f->visit.path, sizeof(path));
    if (share[0]) gd_share_visit_list(f, share, path, "");
}

static void take_entries(visit_t *v, const tr_jv_t *root) {
    const tr_jv_t *list = tr_jv_get(root, "list");
    gd_share_entry_t *grown = realloc(v->entries, ENTRIES_MAX * sizeof(*grown));
    if (!grown) return;
    v->entries = grown;
    if (!v->append) v->count = 0;
    for (size_t i = 0; i < tr_jv_len(list) && v->count < ENTRIES_MAX; ++i) {
        const tr_jv_t *e = tr_jv_at(list, i);
        const char *name = gd_share_str(tr_jv_get(e, "name"));
        if (!name || !name[0] || strlen(name) >= GD_SHARE_NAME_BYTES || strchr(name, '/') ||
            !gd_share_path_ok(name, strlen(name))) {
            continue;
        }
        gd_share_entry_t *to = &v->entries[v->count++];
        snprintf(to->name, sizeof(to->name), "%s", name);
        to->dir = tr_jv_bool(tr_jv_get(e, "dir"), false);
        const int64_t size = tr_jv_i64(tr_jv_get(e, "size"), 0);
        to->size = size > 0 ? (uint64_t)size : 0;
        to->mtime = tr_jv_i64(tr_jv_get(e, "mtime"), 0);
    }
    v->more = tr_jv_bool(tr_jv_get(root, "more"), false) && v->count < ENTRIES_MAX;
}

/* Starts the next file of an upload; ends it after the last. */
static void send_next(gd_folder_t *f) {
    visit_t *v = &f->visit;
    release(f);
    if (v->next >= v->queued) {
        finish(f, MOVE_DONE, NULL);
        return;
    }
    const char *local = v->queue[v->next++], *slash = strrchr(local, '/');
    char path[GD_SHARE_PATH_MAX + 1];
    int n = snprintf(path, sizeof(path), "%s%s%s", v->move_path, v->move_path[0] ? "/" : "", slash + 1);
    snprintf(v->name, sizeof(v->name), "%s", slash + 1);
    struct stat st;
    int fd = open(local, O_RDONLY | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    const char *why = NULL;
    if (n <= 0 || (size_t)n >= sizeof(path) || !gd_share_path_ok(path, (size_t)n)) why = "name";
    else if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) why = "missing";
    if (why) {
        if (fd >= 0) close(fd);
        finish(f, MOVE_FAILED, why);
        return;
    }
    v->out = (outflow_t){.fd = fd, .size = (uint64_t)st.st_size};
    v->done = 0;
    v->size = v->out.size;
    v->r = next_r(v);
    v->moved_ms = v->told_ms = gd_share_now_ms();
    v->told = 0;
    gd_share_visit_log(f);
    tr_jb_t jb;
    gd_share_begin(&jb, "put", v->r);
    tr_jb_kv_str(&jb, "share", v->move_share);
    tr_jb_kv_str(&jb, "path", path);
    tr_jb_kv_uint(&jb, "size", v->size);
    tr_jb_kv_bool(&jb, "replace", false);
    (void)gd_share_send(v->ch, &jb);
}

bool gd_share_visit_put(gd_folder_t *f, const char *share, const char *path, char **files, size_t count) {
    visit_t *v = &f->visit;
    if (v->move == MOVE_RUNNING || count > PUTS_MAX) {
        for (size_t i = 0; i < count; ++i) free(files[i]);
        return false;
    }
    free_queue(v);
    memcpy(v->queue, files, count * sizeof(*files));
    v->queued = count;
    snprintf(v->move_share, sizeof(v->move_share), "%s", share);
    snprintf(v->move_path, sizeof(v->move_path), "%s", path);
    v->move = MOVE_RUNNING;
    v->put = true;
    v->move_why[0] = '\0';
    enter(v, share, path);
    send_next(f);
    return true;
}

bool gd_share_visit_get(gd_folder_t *f, const char *share, const char *path) {
    visit_t *v = &f->visit;
    if (v->move == MOVE_RUNNING) return false;
    const char *slash = strrchr(path, '/');
    snprintf(v->name, sizeof(v->name), "%s", slash ? slash + 1 : path);
    v->move = MOVE_RUNNING;
    v->put = v->started = false;
    v->move_why[0] = '\0';
    v->done = v->size = 0;
    v->r = next_r(v);
    v->moved_ms = gd_share_now_ms();
    enter(v, share, path);
    gd_share_visit_log(f);
    tr_jb_t jb;
    gd_share_begin(&jb, "get", v->r);
    tr_jb_kv_str(&jb, "share", share);
    tr_jb_kv_str(&jb, "path", path);
    (void)gd_share_send(v->ch, &jb);
    return true;
}

/* The file of a download, in Downloads, under a name of its own. */
static const char *begin_download(gd_folder_t *f, uint64_t size) {
    visit_t *v = &f->visit;
    char name[GD_SHARE_NAME_BYTES * 3];
    size_t o = 0;
    for (const char *p = v->name; *p; ++p) { /* tr_transfer decodes percent signs */
        name[o++] = *p;
        if (*p == '%') name[o++] = '2', name[o++] = '5';
    }
    name[o] = '\0';
    int status = 0;
    char err[128];
    if (tr_transfer_begin_upload(f->transfer, name, "downloads", NULL, NULL, NULL, false, &v->down, &status, err,
                                 sizeof(err)) != 0) {
        return "storage";
    }
    struct statvfs fs;
    uint64_t available;
    if (fstatvfs(v->down.fd, &fs) != 0) return "storage";
    if (__builtin_mul_overflow((uint64_t)fs.f_bavail, (uint64_t)fs.f_frsize, &available)) available = UINT64_MAX;
    if (available <= size + GD_SHARE_SPARE) return "space";
    v->started = true;
    v->size = size;
    return NULL;
}

static const char *save(visit_t *v, const uint8_t *data, size_t len) {
    if (len > v->size - v->done) return "storage"; /* more than was announced */
    while (len > 0) {
        ssize_t n = write(v->down.fd, data, len);
        if (n <= 0) return "storage";
        data += n;
        len -= (size_t)n;
        v->done += (uint64_t)n;
    }
    return NULL;
}

bool gd_share_visit_change(gd_folder_t *f, const char *t, const char *share, const char *path, const char *to,
                           bool recursive) {
    visit_t *v = &f->visit;
    if (v->op_r) return false;
    v->note[0] = '\0';
    v->op_r = next_r(v);
    tr_jb_t jb;
    gd_share_begin(&jb, t, v->op_r);
    tr_jb_kv_str(&jb, "share", share);
    tr_jb_kv_str(&jb, "path", path);
    if (to) tr_jb_kv_str(&jb, "to", to);
    if (recursive) tr_jb_kv_bool(&jb, "recursive", true);
    (void)gd_share_send(v->ch, &jb);
    return true;
}

void gd_share_visit_cancel(gd_folder_t *f) {
    if (f->visit.move == MOVE_RUNNING) abandon(f, MOVE_CANCELLED, NULL);
}

void gd_share_visit_packet(gd_folder_t *f, uint8_t kind, const uint8_t *data, size_t len, const tr_jv_t *root) {
    visit_t *v = &f->visit;
    const bool download = v->move == MOVE_RUNNING && !v->put;
    if (kind == DATA) {
        if (!download || !v->started) return;
        const char *why = save(v, data, len);
        if (why) abandon(f, MOVE_FAILED, why);
        else v->moved_ms = gd_share_now_ms(), f->progress = true;
        return;
    }
    const char *t = gd_share_str(tr_jv_get(root, "t"));
    const int64_t r = tr_jv_i64(tr_jv_get(root, "r"), 0);
    if (!t) return;
    if (!strcmp(t, "shares")) {
        take_shares(f, root);
        return;
    }
    if (r < 1) return;
    const bool moving = v->move == MOVE_RUNNING && r == v->r;
    if (!strcmp(t, "entries") && r == v->list_r) {
        v->list_r = 0;
        take_entries(v, root);
    } else if (!strcmp(t, "file") && moving && !v->put && !v->started) {
        const tr_jv_t *size = tr_jv_get(root, "size");
        const int64_t n = tr_jv_i64(size, -1);
        const char *why = tr_jv_is_int(size) && n >= 0 && (uint64_t)n <= GD_SHARE_SIZE_MAX
                              ? begin_download(f, (uint64_t)n) : "storage";
        if (why) abandon(f, MOVE_FAILED, why);
        else v->moved_ms = gd_share_now_ms();
    } else if (!strcmp(t, "end") && moving && !v->put) {
        if (!v->started || v->done != v->size || tr_transfer_finish_upload(f->transfer, &v->down) != 0) {
            finish(f, MOVE_FAILED, "storage");
        } else {
            snprintf(v->saved, sizeof(v->saved), "%s", v->down.full_path);
            finish(f, MOVE_DONE, NULL);
        }
    } else if (!strcmp(t, "ready") && moving && v->put) {
        v->out.ready = true;
    } else if (!strcmp(t, "ok") && moving && v->put && v->out.ended) {
        send_next(f);
        if (v->move != MOVE_RUNNING) relist(f);
    } else if (!strcmp(t, "ok") && r == v->op_r) {
        v->op_r = 0;
        relist(f);
    } else if (!strcmp(t, "no")) {
        const char *why = gd_share_str(tr_jv_get(root, "why"));
        if (moving) finish(f, MOVE_FAILED, why ? why : "storage");
        else if (r == v->list_r) v->list_r = 0, take_why(v->note, why);
        else if (r == v->op_r) v->op_r = 0, take_why(v->note, why);
    }
}

void gd_share_visit_tick(gd_folder_t *f) {
    visit_t *v = &f->visit;
    if (v->move != MOVE_RUNNING || !v->ch) return;
    const uint64_t before = v->out.done, now = gd_share_now_ms();
    const char *why = v->put ? gd_share_flow(v->ch, &v->out, v->r) : NULL;
    if (v->out.done != before) {
        v->done = v->out.done;
        v->moved_ms = now;
        f->progress = true;
    }
    if (now - v->told_ms >= SPEED_MS) {
        const double cur = v->done > v->told ? (double)(v->done - v->told) * 1000.0 / (double)(now - v->told_ms) : 0;
        v->speed = v->speed > 0 ? 0.5 * v->speed + 0.5 * cur : cur;
        v->told = v->done;
        v->told_ms = now;
        gd_share_visit_log(f);
    }
    if (why || now - v->moved_ms >= IDLE_MS) {
        abandon(f, MOVE_FAILED, why ? why : "storage");
        f->progress = true;
    }
}
