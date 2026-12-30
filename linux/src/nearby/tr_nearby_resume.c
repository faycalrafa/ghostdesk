#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Transfers that pause and go on (R27): the clock of the outbox, and what the owner asks for. */

#define TICK_MS 1000

void tr_nearby_set_resume_hook(tr_nearby_t *n, bool (*fn)(void *user, const char *device_id), void *user) {
    pthread_mutex_lock(&n->mu);
    n->resume_hook = fn;
    n->resume_user = user;
    pthread_mutex_unlock(&n->mu);
}

bool tr_nearby_can_resume(tr_nearby_t *n, const char *device_id) {
    pthread_mutex_lock(&n->mu);
    bool (*fn)(void *, const char *) = n->resume_hook;
    void *user = n->resume_user;
    pthread_mutex_unlock(&n->mu);
    return fn && fn(user, device_id);
}

/* Listed, by more than Bluetooth, and with room for one more. */
static bool ready(void *user, const char *peer) {
    tr_nearby_t *n = user;
    pthread_mutex_lock(&n->mu);
    const tr_nearby_seen_t *d = tr_nearby_listed_locked(n, peer);
    const bool ok = d && !tr_nearby_routes_bt_only(d->routes) && n->sends < TR_NEARBY_SENDS_MAX;
    pthread_mutex_unlock(&n->mu);
    return ok;
}

void *tr_nearby_outbox_main(void *arg) {
    tr_nearby_t *n = arg;
    struct pollfd stop = {.fd = n->stop_fd, .events = POLLIN};
    while (poll(&stop, 1, TICK_MS) <= 0) {
        tr_nearby_out_t out;
        tr_nearby_source_t *files = NULL;
        while (tr_nearby_outbox_next(n->outbox, ready, n, &out, &files)) tr_nearby_send_go_on(n, &out, files);
    }
    tr_nearby_worker_done(n);
    return NULL;
}

static void restore(tr_nearby_t *n, const tr_nearby_transfer_t *t) {
    tr_nearby_tls_t none = {.fd = -1, .stop_fd = {-1, -1}};
    tr_nearby_entry_t *e = tr_nearby_transfer_add(n, t, 0);
    if (e) tr_nearby_transfer_finish(n, e, &none, TR_NEARBY_PAUSED, NULL);
}

void tr_nearby_transfers_restore(tr_nearby_t *n) {
    tr_nearby_part_info_t *parts = calloc(TR_NEARBY_TRANSFERS_MAX / 2, sizeof(*parts));
    size_t count = parts ? tr_nearby_parts_list(n->parts, parts, TR_NEARBY_TRANSFERS_MAX / 2) : 0;
    for (size_t i = 0; i < count; ++i) {
        const tr_nearby_part_info_t *p = &parts[i];
        /* ACTIVE: nobody is asked for an answer, so none of them is too many. */
        tr_nearby_transfer_t t = {.incoming = true, .count = p->count, .total = p->total, .done = p->before + p->at,
                                  .state = TR_NEARBY_ACTIVE};
        memcpy(t.id, p->id, sizeof(t.id));
        memcpy(t.tid, p->tid, sizeof(t.tid));
        memcpy(t.peer_id, p->peer, sizeof(t.peer_id));
        memcpy(t.peer_name, p->peer_name, sizeof(t.peer_name));
        memcpy(t.peer_type, p->peer_type, sizeof(t.peer_type));
        memcpy(t.file, p->first, sizeof(t.file));
        memcpy(t.where, p->where, sizeof(t.where));
        memcpy(t.by, p->by, sizeof(t.by));
        restore(n, &t);
    }
    free(parts);
    tr_nearby_out_t outs[TR_NEARBY_TRANSFERS_MAX / 2];
    count = tr_nearby_outbox_list(n->outbox, outs, TR_NEARBY_TRANSFERS_MAX / 2);
    for (size_t i = 0; i < count; ++i) {
        const tr_nearby_out_t *o = &outs[i];
        tr_nearby_out_t same;
        tr_nearby_source_t *files = NULL;
        tr_nearby_transfer_t t = {.count = o->count, .total = o->total, .done = o->done};
        memcpy(t.id, o->id, sizeof(t.id));
        memcpy(t.tid, o->tid, sizeof(t.tid));
        memcpy(t.peer_id, o->peer, sizeof(t.peer_id));
        memcpy(t.peer_name, o->peer_name, sizeof(t.peer_name));
        memcpy(t.peer_type, o->peer_type, sizeof(t.peer_type));
        memcpy(t.by, o->by, sizeof(t.by));
        if (tr_nearby_outbox_get(n->outbox, o->tid, &same, &files)) {
            const char *slash = strrchr(files[0].path, '/');
            snprintf(t.file, sizeof(t.file), "%s", slash ? slash + 1 : files[0].path);
            tr_nearby_sources_free(files, same.count);
        }
        restore(n, &t);
    }
}

bool tr_nearby_pause(tr_nearby_t *n, const char *id) {
    tr_nearby_out_t out;
    tr_nearby_part_info_t *part = calloc(1, sizeof(*part));
    char list[17] = "";
    if (tr_nearby_outbox_pause(n->outbox, id, "me") && tr_nearby_outbox_get(n->outbox, id, &out, NULL)) {
        memcpy(list, out.id, sizeof(list));
    } else if (part && tr_nearby_parts_mark(n->parts, id, "me", part)) {
        memcpy(list, part->id, sizeof(list));
    }
    free(part);
    if (list[0] && !tr_nearby_transfer_stop(n, list, false)) tr_nearby_transfer_set(n, list, TR_NEARBY_PAUSED, "me");
    return list[0] != '\0';
}

bool tr_nearby_resume(tr_nearby_t *n, const char *id) {
    tr_nearby_out_t out;
    tr_nearby_part_info_t *part = calloc(1, sizeof(*part));
    char list[17] = "";
    if (tr_nearby_outbox_pause(n->outbox, id, "") && tr_nearby_outbox_get(n->outbox, id, &out, NULL)) {
        memcpy(list, out.id, sizeof(list));
    } else if (part && tr_nearby_parts_mark(n->parts, id, "", part)) {
        memcpy(list, part->id, sizeof(list));
    }
    free(part);
    if (list[0]) tr_nearby_transfer_set(n, list, TR_NEARBY_PAUSED, "");
    return list[0] != '\0';
}

bool tr_nearby_cancel(tr_nearby_t *n, const char *id) {
    if (!id) return false;
    tr_nearby_out_t out;
    tr_nearby_part_info_t *part = calloc(1, sizeof(*part));
    char list[17] = "";
    if (tr_nearby_outbox_get(n->outbox, id, &out, NULL) && !out.over) {
        memcpy(list, out.id, sizeof(list));
        if (!out.running) tr_nearby_outbox_ended(n->outbox, out.tid, out.done, "", "cancelled");
        else (void)tr_nearby_outbox_pause(n->outbox, id, ""); /* or it would only pause */
    } else if (part && tr_nearby_parts_mark(n->parts, id, "gone", part)) {
        memcpy(list, part->id, sizeof(list));
    }
    free(part);
    if (tr_nearby_transfer_stop(n, list[0] ? list : id, false)) return true;
    if (list[0]) tr_nearby_transfer_set(n, list, TR_NEARBY_CANCELLED, "");
    return list[0] != '\0';
}

bool tr_nearby_send_again(tr_nearby_t *n, const char *id, char out_id[17], char *err, size_t err_cap) {
    tr_nearby_out_t out;
    tr_nearby_source_t *files = NULL;
    out_id[0] = '\0';
    if (!tr_nearby_outbox_get(n->outbox, id, &out, &files) || !out.over) {
        tr_nearby_sources_free(files, files ? out.count : 0);
        snprintf(err, err_cap, "Choose the files again.");
        return false;
    }
    const char *paths[TR_NEARBY_FILES_MAX];
    for (size_t i = 0; i < out.count; ++i) paths[i] = files[i].path;
    const bool ok = tr_nearby_send(n, out.peer, paths, out.count, out_id, err, err_cap);
    tr_nearby_sources_free(files, out.count);
    if (ok) tr_nearby_outbox_remove(n->outbox, id);
    return ok;
}
