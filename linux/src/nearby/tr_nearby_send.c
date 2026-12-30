#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ANSWER_WAIT_MS 70000 /* longer than any receiver waits for its user */

typedef struct {
    tr_nearby_t *owner;
    tr_nearby_entry_t *entry;
    tr_nearby_target_t target;
    tr_nearby_offer_t offer; /* files[i] describes sources[i] */
    tr_nearby_source_t *sources;
    bool via_bluetooth;
    char tid[17];        /* of its entry in the outbox */
    bool again;          /* a later attempt */
    size_t from;         /* what the receiver has: files before it, and `at` bytes of it */
    uint64_t at, done;
} job_t;

typedef struct {
    tr_nearby_state_t state;
    char reason[16];
} outcome_t;

static outcome_t outcome(tr_nearby_state_t state, const char *reason) {
    outcome_t out = {.state = state};
    snprintf(out.reason, sizeof(out.reason), "%s", reason);
    return out;
}

/* `goes_on`: the receiver knows this transfer by its tid. */
static outcome_t broken_off(tr_nearby_io_t io, bool goes_on) {
    /* The receiver says goodbye without a word only when its user cancels. One that can go on says so when
     * it is asked again; until then, its program may as well have been closed. */
    if (io == TR_NEARBY_IO_STOPPED || (io == TR_NEARBY_IO_CLOSED && !goes_on)) {
        return outcome(TR_NEARBY_CANCELLED, "");
    }
    return outcome(TR_NEARBY_FAILED, io == TR_NEARBY_IO_BAD ? "invalid" : "connection");
}

/* At most 63 bytes, cut between characters; a name no peer would accept is replaced. */
void tr_nearby_set_name(tr_nearby_t *n, const char *name) {
    size_t len = name ? strlen(name) : 0;
    if (len >= sizeof(n->name)) {
        len = sizeof(n->name) - 1;
        while (len > 0 && ((unsigned char)name[len] & 0xC0) == 0x80) len--;
    }
    if (len > 0) memcpy(n->name, name, len);
    n->name[len] = '\0';
    tr_nearby_file_t file = {.name = "x"};
    tr_nearby_offer_t offer = {.files = &file, .count = 1};
    memcpy(offer.name, n->name, sizeof(offer.name));
    char *json = tr_nearby_offer_build(&offer);
    if (!json) snprintf(n->name, sizeof(n->name), "Lightsout");
    free(json);
}

/* ---- worker ---- */

/* Reads the reply that ends the transfer. `complete`: every byte was sent. */
static outcome_t final_reply(job_t *j, tr_nearby_tls_t *t, bool complete) {
    char *json = NULL;
    size_t len = 0;
    tr_nearby_reply_t r;
    tr_nearby_io_t io = tr_nearby_frame_read(t, &json, &len, tr_nearby_now_ms() + TR_NEARBY_IDLE_MS);
    if (io != TR_NEARBY_IO_OK) return broken_off(io, j->offer.tid[0] != 0);
    bool ok = tr_nearby_reply_parse(json, len, &r);
    free(json);
    if (ok && strcmp(r.type, "error") == 0) return outcome(TR_NEARBY_FAILED, r.reason);
    if (ok && complete && strcmp(r.type, "done") == 0 && (uint64_t)r.saved == j->offer.count) {
        return outcome(TR_NEARBY_DONE, "");
    }
    return outcome(TR_NEARBY_FAILED, "invalid");
}

/* The file checked before connecting, or -1 when it was replaced since. */
static int reopen(const tr_nearby_source_t *s, bool strict) {
    struct stat st;
    int fd = open(s->path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    if (fd >= 0 && (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_dev != s->dev ||
                    st.st_ino != s->ino || (strict && !tr_nearby_source_same(s, &st)))) {
        close(fd);
        fd = -1;
    }
    return fd;
}

/* DONE when exactly `size` bytes of the file were sent. */
static outcome_t stream_file(job_t *j, tr_nearby_tls_t *t, size_t index, uint64_t at, char *buf, size_t chunk) {
    const bool strict = j->offer.tid[0] != '\0';
    int fd = reopen(&j->sources[index], strict);
    if (fd < 0) return outcome(TR_NEARBY_FAILED, strict ? "changed" : "size");
    if (at > 0 && lseek(fd, (off_t)at, SEEK_SET) != (off_t)at) {
        close(fd);
        return outcome(TR_NEARBY_FAILED, "storage");
    }
    outcome_t out = outcome(TR_NEARBY_DONE, "");
    for (uint64_t left = j->offer.files[index].size - at; left > 0;) {
        ssize_t n = read(fd, buf, left < chunk ? (size_t)left : chunk);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            out = outcome(TR_NEARBY_FAILED, n == 0 ? "size" : "storage");
            break;
        }
        /* The receiver speaks early only to report a problem. */
        tr_nearby_io_t io = tr_nearby_tls_peek(t);
        if (io == TR_NEARBY_IO_OK) {
            out = final_reply(j, t, false);
            break;
        }
        if (io == TR_NEARBY_IO_TIMEOUT) {
            io = tr_nearby_tls_write(t, buf, (size_t)n, TR_NEARBY_IDLE_MS);
        }
        if (io != TR_NEARBY_IO_OK) {
            out = broken_off(io, j->offer.tid[0] != 0);
            break;
        }
        left -= (uint64_t)n;
        j->done += (uint64_t)n;
        tr_nearby_transfer_progress(j->owner, j->entry, j->done);
    }
    close(fd);
    return out;
}

/* Once the offer is written there is no second try: the user there may have seen it. */
static outcome_t ask(job_t *j, tr_nearby_tls_t *t) {
    bool tried_fast = false;
    if (j->offer.total > TR_NEARBY_BT_FILES_MAX && tr_nearby_routes_bt_only(j->target.routes)) {
        tried_fast = true;
        char nm[64], tp[8], us[64];
        if (!tr_nearby_try_fast(j->owner, j->target.id) ||
            !tr_nearby_target(j->owner, j->target.id, &j->target, nm, tp, us) ||
            tr_nearby_routes_bt_only(j->target.routes)) {
            return outcome(TR_NEARBY_FAILED, "slow");
        }
    }
    int route = -1;
    const char *why = tr_nearby_reach_route(j->owner, &j->target, t, &route);
    if (!why && route == TR_NEARBY_BLUETOOTH && j->offer.total > TR_NEARBY_BT_FILES_MAX) {
        tr_nearby_tls_close(t, false);
        char nm[64], tp[8], us[64];
        if (tried_fast || !tr_nearby_try_fast(j->owner, j->target.id) ||
            !tr_nearby_target(j->owner, j->target.id, &j->target, nm, tp, us)) {
            return outcome(TR_NEARBY_FAILED, "slow");
        }
        why = tr_nearby_reach_route(j->owner, &j->target, t, &route);
        if (!why && route == TR_NEARBY_BLUETOOTH) {
            tr_nearby_tls_close(t, false);
            return outcome(TR_NEARBY_FAILED, "slow");
        }
    }
    if (why) return outcome(why[0] ? TR_NEARBY_FAILED : TR_NEARBY_CANCELLED, why);
    j->via_bluetooth = route == TR_NEARBY_BLUETOOTH;
    pthread_mutex_lock(&j->owner->mu);
    j->entry->pub.via_direct = route == TR_NEARBY_DIRECT;
    j->entry->pub.via_tailnet = route == TR_NEARBY_TAILNET;
    j->entry->pub.via_bluetooth = j->via_bluetooth;
    j->entry->pub.via_direct = route == TR_NEARBY_DIRECT;
    pthread_mutex_unlock(&j->owner->mu);
    tr_nearby_io_t io = tr_nearby_frame_write(t, tr_nearby_offer_build(&j->offer), TR_NEARBY_OFFER_MS);
    if (io != TR_NEARBY_IO_OK) return broken_off(io, j->offer.tid[0] != 0);

    char *json = NULL;
    size_t len = 0;
    io = tr_nearby_frame_read(t, &json, &len, tr_nearby_now_ms() + ANSWER_WAIT_MS);
    if (io == TR_NEARBY_IO_TIMEOUT) return outcome(TR_NEARBY_FAILED, "timeout");
    if (io != TR_NEARBY_IO_OK) return broken_off(io, j->offer.tid[0] != 0);
    tr_nearby_reply_t r;
    bool ok = tr_nearby_reply_parse(json, len, &r);
    free(json);
    if (ok && strcmp(r.type, "refuse") == 0) return outcome(TR_NEARBY_REFUSED, r.reason);
    if (ok && strcmp(r.type, "error") == 0) return outcome(TR_NEARBY_FAILED, r.reason);
    if (!ok || strcmp(r.type, "accept") != 0) return outcome(TR_NEARBY_FAILED, "invalid");
    if (r.file >= 0) { /* where to go on, which must be within what was offered */
        const size_t file = (size_t)r.file;
        if (!j->offer.tid[0] || file > j->offer.count ||
            (uint64_t)r.at > (file < j->offer.count ? j->offer.files[file].size : 0)) {
            return outcome(TR_NEARBY_FAILED, "invalid");
        }
        j->from = file;
        j->at = j->done = (uint64_t)r.at;
        for (size_t i = 0; i < file; ++i) j->done += j->offer.files[i].size;
    }
    return outcome(TR_NEARBY_ACTIVE, "");
}

static outcome_t stream_all(job_t *j, tr_nearby_tls_t *t) {
    size_t chunk = j->via_bluetooth ? TR_NEARBY_BT_CHUNK : TR_NEARBY_CHUNK;
    char *buf = malloc(chunk);
    if (!buf) return outcome(TR_NEARBY_FAILED, "storage");
    outcome_t out = outcome(TR_NEARBY_DONE, "");
    tr_nearby_transfer_progress(j->owner, j->entry, j->done);
    for (size_t i = j->from; i < j->offer.count && out.state == TR_NEARBY_DONE; ++i) {
        out = stream_file(j, t, i, i == j->from ? j->at : 0, buf, chunk);
    }
    free(buf);
    return out.state == TR_NEARBY_DONE ? final_reply(j, t, true) : out;
}

static void job_free(job_t *j) {
    if (!j) return;
    tr_nearby_sources_free(j->sources, j->offer.count);
    tr_nearby_offer_free(&j->offer);
    free(j);
}

static void release_send(tr_nearby_t *n) {
    pthread_mutex_lock(&n->mu);
    n->sends--;
    pthread_mutex_unlock(&n->mu);
}

/* What becomes of a transfer whose connection ended: over, or paused until the next attempt. */
static outcome_t settle(job_t *j, outcome_t out) {
    tr_nearby_t *n = j->owner;
    tr_nearby_out_t now = {0};
    (void)tr_nearby_outbox_get(n->outbox, j->tid, &now, NULL);
    const char *why = out.reason;
    const bool tid = j->offer.tid[0] != '\0', quit = atomic_load(&n->quit), mine = strcmp(now.by, "me") == 0;
    const bool lost = !strcmp(why, "connection") || !strcmp(why, "unreachable") || !strcmp(why, "identity") ||
                      (out.state == TR_NEARBY_REFUSED && !strcmp(why, "busy"));
    const bool theirs = !strcmp(why, "paused");
    if (out.state == TR_NEARBY_DONE) {
        tr_nearby_outbox_remove(n->outbox, j->tid);
        return out;
    }
    if (mine || (tid && (quit || lost || theirs))) {
        const char *by = mine ? "me" : theirs ? "them" : "";
        tr_nearby_outbox_ended(n->outbox, j->tid, j->done, by, NULL);
        tr_nearby_transfer_note(n, j->entry, NULL, by, NULL);
        /* After a week without a byte the outbox gave it up. */
        if (!tr_nearby_outbox_get(n->outbox, j->tid, &now, NULL) || !now.over) return outcome(TR_NEARBY_PAUSED, "");
        return outcome(TR_NEARBY_FAILED, "connection");
    }
    tr_nearby_outbox_ended(n->outbox, j->tid, j->done, "", why[0] ? why : "cancelled");
    return out;
}

static void *send_main(void *arg) {
    job_t *j = arg;
    tr_nearby_t *n = j->owner;
    tr_nearby_tls_t t = {.fd = -1, .stop_fd = {n->stop_fd, j->entry->stop_fd}};
    if (!j->again) tr_nearby_transfer_announce(n, j->entry);
    if (j->again || (!tr_nearby_routes_bt_only(j->target.routes) && tr_nearby_can_resume(n, j->target.id))) {
        memcpy(j->offer.tid, j->tid, sizeof(j->tid));
        tr_nearby_transfer_note(n, j->entry, j->tid, NULL, NULL);
    } else {
        tr_nearby_outbox_plain(n->outbox, j->tid);
    }
    outcome_t out = ask(j, &t);
    if (out.state == TR_NEARBY_ACTIVE) {
        tr_nearby_transfer_activate(n, j->entry);
        out = stream_all(j, &t);
    }
    out = settle(j, out);
    tr_nearby_transfer_finish(n, j->entry, &t, out.state, out.reason);
    tr_nearby_tls_close(&t, false);
    job_free(j);
    release_send(n);
    tr_nearby_worker_done(n);
    return NULL;
}

/* ---- starting ---- */

/* Last path component, without trailing slashes. */
static void base_name(const char *path, char out[256]) {
    size_t end = strlen(path);
    while (end > 1 && path[end - 1] == '/') end--;
    size_t start = end;
    while (start > 0 && path[start - 1] != '/') start--;
    size_t len = end - start;
    if (len > 255) len = 255;
    memcpy(out, path + start, len);
    out[len] = '\0';
}

static bool sendable_text(const char *name, const tr_nearby_file_t *file) {
    tr_nearby_file_t copy = *file;
    tr_nearby_offer_t offer = {.files = &copy, .count = 1};
    snprintf(offer.name, sizeof(offer.name), "%s", name);
    char *json = tr_nearby_offer_build(&offer);
    bool ok = json != NULL;
    free(json);
    return ok;
}

/* Files are opened again when their turn comes: holding up to 256 of them during
 * the wait could leave the host without descriptors. */
static bool check_file(job_t *j, size_t i, const char *path, char *err, size_t err_cap) {
    tr_nearby_file_t *file = &j->offer.files[i];
    tr_nearby_source_t *s = &j->sources[i];
    base_name(path, file->name);
    if (!sendable_text(j->offer.name, file)) {
        snprintf(err, err_cap, "A file name cannot be read as text.");
        return false;
    }
    struct stat st;
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_NOCTTY | O_CLOEXEC);
    bool ok = fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
              (s->path = strdup(path)) != NULL;
    if (fd >= 0) close(fd);
    if (!ok) {
        snprintf(err, err_cap, "%s is not a file that can be sent.", file->name);
        return false;
    }
    tr_nearby_source_take(s, &st);
    file->size = s->size;
    return true;
}

static void introduce(job_t *j) {
    snprintf(j->offer.name, sizeof(j->offer.name), "%s", j->owner->name);
    snprintf(j->offer.device, sizeof(j->offer.device), "desktop");
    tr_nearby_own_user(j->owner, j->offer.user);
}

static bool prepare(job_t *j, const char *const *paths, size_t count, char *err, size_t err_cap) {
    tr_nearby_offer_t *offer = &j->offer;
    introduce(j);
    offer->files = calloc(count, sizeof(*offer->files));
    j->sources = calloc(count, sizeof(*j->sources));
    if (!offer->files || !j->sources) {
        snprintf(err, err_cap, "Not enough memory.");
        return false;
    }
    offer->count = count;
    for (size_t i = 0; i < count; ++i) {
        if (!paths[i] || !paths[i][0]) {
            snprintf(err, err_cap, "A file path is empty.");
            return false;
        }
        if (!check_file(j, i, paths[i], err, err_cap)) return false;
        offer->total += offer->files[i].size; /* an excess is caught by the build below */
    }
    char *json = tr_nearby_offer_build(offer);
    bool ok = json != NULL;
    free(json);
    if (!ok) snprintf(err, err_cap, "These files are too many or too large to send at once.");
    return ok;
}

/* Reserves one of the sends, which keeps a place in the transfer list. */
static bool claim_send(tr_nearby_t *n, const char *device_id, job_t *j, tr_nearby_transfer_t *init,
                       char *err, size_t err_cap) {
    pthread_mutex_lock(&n->mu);
    const tr_nearby_seen_t *d = tr_nearby_listed_locked(n, device_id);
    bool room = n->sends < TR_NEARBY_SENDS_MAX;
    if (d && room) {
        const tr_mdns_found_t *f = &d->found;
        n->sends++;
        memcpy(j->target.routes, d->routes, sizeof(d->routes));
        int best = -1;
        for (int k = 0; k < TR_NEARBY_ROUTES && best < 0; ++k) {
            if (tr_nearby_route_present(&d->routes[k], k)) best = k;
        }
        init->via_direct = best == TR_NEARBY_DIRECT;
        init->via_tailnet = best == TR_NEARBY_TAILNET;
        init->via_bluetooth = best == TR_NEARBY_BLUETOOTH;
        memcpy(j->target.id, f->id, sizeof(j->target.id));
        snprintf(init->peer_id, sizeof(init->peer_id), "%s", f->id);
        snprintf(init->peer_name, sizeof(init->peer_name), "%s", f->name);
        snprintf(init->peer_type, sizeof(init->peer_type), "%s", f->type);
        memcpy(init->user, f->user, sizeof(init->user));
    }
    pthread_mutex_unlock(&n->mu);
    if (!d) {
        snprintf(err, err_cap, "That device is no longer nearby.");
    } else if (!room) {
        snprintf(err, err_cap, "Too many transfers are running. Try again when one ends.");
    }
    return d && room;
}

/* Lists the transfer, puts a new one into the outbox and starts its thread. On failure `j` stays the caller's. */
static bool launch(job_t *j, tr_nearby_transfer_t *init, char out_id[17], char *err, size_t err_cap) {
    tr_nearby_t *n = j->owner;
    snprintf(init->file, sizeof(init->file), "%s", j->offer.files[0].name);
    init->total = j->offer.total;
    j->entry = j->again || tr_nearby_random_id(j->tid) ? tr_nearby_transfer_add(n, init, 0) : NULL;
    bool kept = j->entry != NULL;
    if (kept && !j->again) {
        tr_nearby_out_t e = {.count = init->count, .total = init->total};
        memcpy(e.tid, j->tid, sizeof(e.tid));
        memcpy(e.id, j->entry->pub.id, sizeof(e.id));
        snprintf(e.peer, sizeof(e.peer), "%s", init->peer_id);
        snprintf(e.peer_name, sizeof(e.peer_name), "%s", init->peer_name);
        snprintf(e.peer_type, sizeof(e.peer_type), "%s", init->peer_type);
        kept = tr_nearby_outbox_add(n->outbox, &e, j->sources);
    }
    /* Copied now: once the worker runs, the entry is its own. */
    if (kept) snprintf(out_id, 17, "%s", j->entry->pub.id);
    if (kept && tr_nearby_spawn(n, send_main, j)) return true;
    out_id[0] = '\0';
    snprintf(err, err_cap, kept || !j->entry ? "The transfer could not be started."
                                            : "Too many transfers wait. Try again when one ends.");
    tr_nearby_tls_t none = {.fd = -1, .stop_fd = {-1, -1}};
    if (j->entry) tr_nearby_transfer_finish(n, j->entry, &none, TR_NEARBY_FAILED, "");
    if (!j->again) tr_nearby_outbox_remove(n->outbox, j->tid);
    return false;
}

bool tr_nearby_send(tr_nearby_t *n, const char *device_id, const char *const *paths, size_t count,
                    char out_transfer_id[17], char *err, size_t err_cap) {
    if (err_cap) err[0] = '\0';
    out_transfer_id[0] = '\0';
    if (!paths || count == 0 || count > TR_NEARBY_FILES_MAX) {
        snprintf(err, err_cap, "Choose between 1 and %u files.", TR_NEARBY_FILES_MAX);
        return false;
    }
    job_t *j = calloc(1, sizeof(*j));
    if (!j) {
        snprintf(err, err_cap, "Not enough memory.");
        return false;
    }
    j->owner = n;
    tr_nearby_transfer_t init = {.count = count};
    if (!claim_send(n, device_id, j, &init, err, err_cap)) {
        job_free(j);
        return false;
    }
    bool ok = prepare(j, paths, count, err, err_cap) && launch(j, &init, out_transfer_id, err, err_cap);
    if (ok) return true;
    job_free(j);
    release_send(n);
    return false;
}

void tr_nearby_send_go_on(tr_nearby_t *n, const tr_nearby_out_t *out, tr_nearby_source_t *files) {
    char err[320], id[17];
    job_t *j = calloc(1, sizeof(*j));
    tr_nearby_transfer_t init = {.count = out->count, .done = out->done};
    if (j) {
        j->owner = n;
        j->again = true;
        j->done = out->done;
        memcpy(j->tid, out->tid, sizeof(j->tid));
        memcpy(init.id, out->id, sizeof(init.id));
        memcpy(init.tid, out->tid, sizeof(init.tid));
    }
    if (!j || !claim_send(n, out->peer, j, &init, err, sizeof(err))) {
        free(j);
        tr_nearby_sources_free(files, out->count);
        tr_nearby_outbox_ended(n->outbox, out->tid, out->done, "", NULL);
        return;
    }
    introduce(j);
    j->sources = files;
    j->offer.count = out->count;
    j->offer.total = out->total;
    j->offer.files = calloc(out->count, sizeof(*j->offer.files));
    for (size_t i = 0; j->offer.files && i < out->count; ++i) {
        base_name(files[i].path, j->offer.files[i].name);
        j->offer.files[i].size = files[i].size;
    }
    if (j->offer.files && launch(j, &init, id, err, sizeof(err))) return;
    job_free(j);
    release_send(n);
    tr_nearby_outbox_ended(n->outbox, out->tid, out->done, "", NULL);
}
