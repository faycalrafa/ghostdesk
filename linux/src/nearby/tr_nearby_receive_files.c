#define TR_NEARBY_INTERNAL
#include "tr_nearby.h"
#include "tr_nearby_receive_files.h"

#include "transfer/tr_transfer_internal.h"

#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/statvfs.h>
#include <unistd.h>

/* The files of an offer: room for them, the owner's answer, and saving them. */

/* A sender that brings less than this within the idle limit counts as idle. */
#define PROGRESS_MIN 1024
#define SPARE_SPACE (UINT64_C(64) << 20)

typedef struct {
    tr_nearby_state_t state;
    const char *reason;
    bool cut; /* the connection ended, not the sense of it: it may go on */
} outcome_t;

/* ---- asking ---- */

/* NULL when `total` fits in the Downloads folder with room to spare. */
const char *tr_nearby_space_problem(uint64_t total) {
    char dir[PATH_MAX];
    struct statvfs fs;
    tr_transfer_resolve_user_dir("XDG_DOWNLOAD_DIR", "Downloads", dir, sizeof(dir));
    if (statvfs(dir, &fs) != 0) return "storage";
    uint64_t available;
    if (__builtin_mul_overflow((uint64_t)fs.f_bavail, (uint64_t)fs.f_frsize, &available)) {
        available = UINT64_MAX;
    }
    return available > total + SPARE_SPACE ? NULL : "space";
}

static int take_answer(tr_nearby_t *n, tr_nearby_entry_t *e) {
    pthread_mutex_lock(&n->mu);
    int answer = e->answer;
    if (answer == TR_NEARBY_ANSWER_NONE) e->answer = TR_NEARBY_ANSWER_LATE;
    pthread_mutex_unlock(&n->mu);
    return answer;
}

/* ACTIVE when accepted. The sender must stay silent, so any byte ends the request. */
static outcome_t wait_for_answer(tr_nearby_t *n, tr_nearby_entry_t *e, tr_nearby_tls_t *t) {
    int64_t deadline = tr_nearby_now_ms() + n->answer_timeout_ms;
    for (;;) {
        tr_nearby_io_t io = tr_nearby_tls_peek(t);
        if (io == TR_NEARBY_IO_OK) return (outcome_t){TR_NEARBY_FAILED, "invalid", false};
        if (io != TR_NEARBY_IO_TIMEOUT) return (outcome_t){TR_NEARBY_CANCELLED, NULL, false};
        io = tr_nearby_tls_wait(t, POLLIN, e->answer_fd, deadline);
        if (io == TR_NEARBY_IO_OK) continue;
        if (io == TR_NEARBY_IO_STOPPED) return (outcome_t){TR_NEARBY_CANCELLED, NULL, false};
        switch (take_answer(n, e)) { /* one given at the last moment still counts */
        case TR_NEARBY_ANSWER_YES:
            return (outcome_t){TR_NEARBY_ACTIVE, NULL, false};
        case TR_NEARBY_ANSWER_NO:
            return (outcome_t){TR_NEARBY_REFUSED, "declined", false};
        default:
            return (outcome_t){TR_NEARBY_REFUSED, "timeout", false};
        }
    }
}

/* ---- saving ---- */

static outcome_t broken_off(tr_nearby_io_t io) {
    if (io == TR_NEARBY_IO_STOPPED) return (outcome_t){TR_NEARBY_CANCELLED, NULL, true};
    bool closed = io == TR_NEARBY_IO_CLOSED || io == TR_NEARBY_IO_CUT;
    return (outcome_t){TR_NEARBY_FAILED, closed ? "size" : "connection", io != TR_NEARBY_IO_BAD};
}

static const char *write_file(int fd, const char *buf, size_t len) {
    while (len > 0) {
        ssize_t w = write(fd, buf, len);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return (w < 0 && (errno == ENOSPC || errno == EDQUOT)) ? "space" : "storage";
        buf += w;
        len -= (size_t)w;
    }
    return NULL;
}

/* tr_transfer decodes percent signs, which here are ordinary characters. */
static void escape_percent(const char *name, char out[256 * 3]) {
    size_t o = 0;
    for (; *name; ++name) {
        out[o++] = *name;
        if (*name == '%') {
            out[o++] = '2';
            out[o++] = '5';
        }
    }
    out[o] = '\0';
}

/* How a transfer moves on. Across files, or many small ones would seem slow. */
typedef struct {
    uint64_t done;
    uint64_t mark;    /* `done` when the time was last extended */
    int64_t deadline;
} pace_t;

static bool open_new(tr_nearby_t *n, const char *file, tr_upload_handle_t *h) {
    char name[256 * 3], err[128];
    int status = 0;
    escape_percent(file, name);
    return tr_transfer_begin_upload(n->transfer, name, "downloads", NULL, NULL, NULL, false, h, &status, err,
                                    sizeof(err)) == 0;
}

/* Reads what is left of a file that is open at `at`. DONE when it is saved under its final name; else nothing
 * is left of it, unless it was cut and `tid` is set: then the part stays. */
static outcome_t save_file(tr_nearby_t *n, tr_nearby_entry_t *e, tr_nearby_tls_t *t, const tr_nearby_file_t *file,
                           tr_upload_handle_t *h, uint64_t at, bool last, bool tid, char *buf, pace_t *pace) {
    outcome_t out = {TR_NEARBY_DONE, NULL, false};
    for (uint64_t left = file->size - at; left > 0 && out.state == TR_NEARBY_DONE;) {
        size_t got = 0;
        tr_nearby_io_t io = tr_nearby_tls_read(
            t, buf, left < TR_NEARBY_CHUNK ? (size_t)left : TR_NEARBY_CHUNK, &got,
            pace->deadline);
        if (io != TR_NEARBY_IO_OK) {
            out = broken_off(io);
            break;
        }
        int64_t before = tr_nearby_now_ms();
        const char *problem = write_file(h->fd, buf, got);
        if (problem) out = (outcome_t){TR_NEARBY_FAILED, problem, false};
        left -= got;
        pace->done += got;
        if (pace->done - pace->mark >= PROGRESS_MIN) {
            pace->mark = pace->done;
            pace->deadline = tr_nearby_now_ms() + n->idle_ms;
        } else {
            pace->deadline += tr_nearby_now_ms() - before; /* a slow disk is not the sender's fault */
        }
        tr_nearby_transfer_progress(n, e, pace->done);
    }
    if (out.state == TR_NEARBY_DONE && last && tr_nearby_tls_peek(t) == TR_NEARBY_IO_OK) {
        out = (outcome_t){TR_NEARBY_FAILED, "size", false};
    }
    if (out.state != TR_NEARBY_DONE) {
        if (tid && out.cut) tr_transfer_keep_upload(h);
        else tr_transfer_abort_upload(n->transfer, h);
    } else if (tr_transfer_finish_upload(n->transfer, h) != 0) {
        out = (outcome_t){TR_NEARBY_FAILED, "storage", false};
    } else {
        tr_nearby_transfer_note(n, e, NULL, NULL, h->full_path);
    }
    return out;
}

static outcome_t save_all(tr_nearby_t *n, tr_nearby_entry_t *e, tr_nearby_tls_t *t, const tr_nearby_offer_t *offer,
                          const char *tid, const tr_nearby_part_info_t *part) {
    size_t from = part ? part->file : 0;
    uint64_t at = part ? part->at : 0;
    tr_upload_handle_t h;
    bool open = part && part->location[0] && from < offer->count &&
                tr_transfer_reopen_upload(n->transfer, part->location, offer->files[from].name, at, &h);
    if (!open) at = 0; /* the part is gone: this file from its start */
    tr_nearby_io_t io = tr_nearby_frame_write(
        t, tid ? tr_nearby_accept_build(from, at) : tr_nearby_reply_build("accept", NULL, 0), TR_NEARBY_IDLE_MS);
    char *buf = io == TR_NEARBY_IO_OK ? malloc(TR_NEARBY_CHUNK) : NULL;
    if (!buf) {
        if (open) tr_transfer_keep_upload(&h);
        return io != TR_NEARBY_IO_OK ? broken_off(io) : (outcome_t){TR_NEARBY_FAILED, "storage", false};
    }
    outcome_t out = {TR_NEARBY_DONE, NULL, false};
    pace_t pace = {.done = (part ? part->before : 0) + at, .deadline = tr_nearby_now_ms() + n->idle_ms};
    pace.mark = pace.done;
    tr_nearby_transfer_progress(n, e, pace.done);
    for (size_t i = from; i < offer->count && out.state == TR_NEARBY_DONE; ++i) {
        if (!open && !open_new(n, offer->files[i].name, &h)) {
            out = (outcome_t){TR_NEARBY_FAILED, "storage", false};
            break;
        }
        if (tid && !open) tr_nearby_parts_at(n->parts, tid, i, h.temp_path, NULL);
        out = save_file(n, e, t, &offer->files[i], &h, open ? at : 0, i + 1 == offer->count, tid != NULL, buf, &pace);
        open = false;
        if (tid && out.state == TR_NEARBY_DONE) tr_nearby_parts_at(n->parts, tid, i + 1, "", h.full_path);
    }
    free(buf);
    return out;
}

bool tr_nearby_part_known(tr_nearby_t *n, const tr_nearby_transfer_t *init, tr_nearby_offer_t *offer,
                          tr_nearby_part_info_t *part, tr_nearby_part_verdict_t *known, const char **refusal) {
    if (init->via_bluetooth) offer->tid[0] = '\0';
    if (!offer->tid[0]) return false;
    *known = tr_nearby_parts_offer(n->parts, init->peer_id, offer, part, refusal);
    if (*known != TR_NEARBY_PART_NO) return false;
    if (strcmp(*refusal, "busy") == 0) { /* the old connection is dead, or this one would not be here */
        tr_nearby_transfer_t list[TR_NEARBY_TRANSFERS_MAX];
        size_t count = tr_nearby_transfers(n, list, TR_NEARBY_TRANSFERS_MAX);
        for (size_t i = 0; i < count; ++i) {
            if (list[i].incoming && strcmp(list[i].tid, offer->tid) == 0) (void)tr_nearby_transfer_stop(n, list[i].id, true);
        }
    }
    return true;
}

/* The connection of a transfer with a `tid` ended: is it over, or paused? */
static outcome_t settle(tr_nearby_t *n, tr_nearby_entry_t *e, const char *tid, outcome_t out) {
    char by[8];
    tr_nearby_parts_by(n->parts, tid, by);
    pthread_mutex_lock(&n->mu);
    const bool replaced = e->replaced;
    pthread_mutex_unlock(&n->mu);
    const bool stopped = out.state == TR_NEARBY_CANCELLED;
    const bool keep = out.state != TR_NEARBY_DONE && out.cut && strcmp(by, "gone") != 0 &&
                      (!stopped || replaced || by[0] || atomic_load(&n->quit));
    /* What is complete is remembered too: the last word may not have arrived. */
    tr_nearby_parts_end(n->parts, tid, keep || out.state == TR_NEARBY_DONE);
    if (!keep) return out;
    tr_nearby_transfer_note(n, e, NULL, by, NULL);
    return (outcome_t){TR_NEARBY_PAUSED, by[0] ? "paused" : NULL, true};
}

/* Runs an offer that passed every check, up to the last message. `direct`: without asking. */
void tr_nearby_run_request(tr_nearby_t *n, tr_nearby_conn_t *c, tr_nearby_tls_t *t, tr_nearby_entry_t *e,
                           const tr_nearby_offer_t *offer, bool direct, const tr_nearby_part_info_t *part) {
    outcome_t out = {TR_NEARBY_ACTIVE, NULL, false};
    if (!direct) {
        tr_nearby_transfer_announce(n, e);
        out = wait_for_answer(n, e, t);
    }
    /* A withdrawn request counts too, or repeating it would never be stopped. */
    bool strike = out.state != TR_NEARBY_ACTIVE;
    if (strike) {
        pthread_mutex_lock(&n->mu);
        tr_nearby_guard_strike(&n->guard, c->addr, tr_nearby_now_ms());
        pthread_mutex_unlock(&n->mu);
    } else {
        const char *tid = offer->tid[0] && (part || tr_nearby_parts_begin(n->parts, e->pub.id, e->pub.peer_id,
                                                                          e->pub.peer_name, offer))
                              ? offer->tid : NULL;
        tr_nearby_transfer_activate(n, e);
        out = save_all(n, e, t, offer, tid, part);
        if (tid) out = settle(n, e, tid, out);
    }
    const bool paused = out.state == TR_NEARBY_PAUSED;
    tr_nearby_transfer_finish(n, e, t, out.state, paused ? NULL : out.reason);

    char *reply = NULL;
    if (out.state == TR_NEARBY_DONE) {
        reply = tr_nearby_reply_build("done", NULL, (int64_t)offer->count);
    } else if (out.reason) { /* none was accepted yet when `strike` is set */
        reply = tr_nearby_reply_build(strike ? "refuse" : "error", out.reason, 0);
    }
    /* No reply when cancelled or lost: closing says it all. A goodbye means "cancelled", so a transfer that
     * goes on is cut without one. */
    if (reply) (void)tr_nearby_frame_write(t, reply, TR_NEARBY_HANDSHAKE_MS);
    if (paused && !reply) t->broken = true;
    tr_nearby_tls_close(t, true);
}
